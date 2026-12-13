/* chd.c — CHD disc images through libchdr (see chd.h).
 *
 * libchdr is compiled into this one object from its single-file build
 * (unity.c in its source tree: release/fetch.sh libchdr, -I that folder and
 * its include/).
 *
 * Layouts: chdman createdvd stores 2048-byte sectors back to back; so does
 * createhd on an .iso. createcd stores frames of 2352 + 96 bytes with the
 * sector's data at the start (cooked tracks) or after the 16- or 24-byte
 * raw header. Which one it is shows at sector 16, where every ISO 9660
 * volume has "CD001". */
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define WANT_RAW_DATA_SECTOR 1
#define WANT_SUBCODE 1
#define VERIFY_BLOCK_CRC 1
#include "unity.c"

#include "chd.h"

#define CACHE_N 16          /* decoded hunks kept; the game reads a movie and its sound side by side */

struct ChdDisc {
    FILE *f;
    chd_file *chd;
    uint32_t hunk_bytes, hunk_count;
    uint32_t frame;         /* bytes from one sector to the next */
    uint32_t skip;          /* bytes before the data in a frame */
    uint64_t bytes;         /* logical size */
    uint8_t *buf[CACHE_N];
    uint32_t tag[CACHE_N];
    int used[CACHE_N], next;
};

int chddisc_probe(FILE *f) {
    char sig[8];
    int is = fseek(f, 0, SEEK_SET) == 0 && fread(sig, 1, 8, f) == 8 && memcmp(sig, "MComprHD", 8) == 0;
    fseek(f, 0, SEEK_SET);
    return is;
}

static const uint8_t *hunk(ChdDisc *d, uint32_t n) {
    for (int i = 0; i < CACHE_N; i++) if (d->used[i] && d->tag[i] == n) return d->buf[i];
    int i = d->next; d->next = (d->next + 1) % CACHE_N;
    d->used[i] = 0;
    if (chd_read(d->chd, n, d->buf[i]) != CHDERR_NONE) return 0;
    d->used[i] = 1; d->tag[i] = n;
    return d->buf[i];
}

/* Logical bytes [pos, pos+len); zeros past the end. */
static int read_bytes(ChdDisc *d, uint64_t pos, uint32_t len, uint8_t *dst) {
    while (len) {
        if (pos >= d->bytes) { memset(dst, 0, len); return 1; }
        uint32_t n = (uint32_t)(pos / d->hunk_bytes), off = (uint32_t)(pos % d->hunk_bytes);
        uint32_t take = d->hunk_bytes - off;
        if (take > len) take = len;
        const uint8_t *h = hunk(d, n);
        if (!h) return 0;
        memcpy(dst, h + off, take);
        dst += take; pos += take; len -= take;
    }
    return 1;
}

int chddisc_read(ChdDisc *d, uint32_t lsn, uint32_t count, void *dst) {
    uint8_t *p = dst;
    if (d->frame == 2048) return read_bytes(d, (uint64_t)lsn * 2048, count * 2048, p);
    for (uint32_t i = 0; i < count; i++)
        if (!read_bytes(d, (uint64_t)(lsn + i) * d->frame + d->skip, 2048, p + (size_t)i * 2048)) return 0;
    return 1;
}

static void fail(char *err, size_t errlen, const char *why) { if (err && errlen) snprintf(err, errlen, "%s", why); }

ChdDisc *chddisc_open(FILE *f, char *err, size_t errlen) {
    chd_file *chd = 0;
    chd_error e = chd_open_file(f, CHD_OPEN_READ, 0, &chd);
    if (e != CHDERR_NONE) {
        fclose(f);
        fail(err, errlen, e == CHDERR_REQUIRES_PARENT ? "it is a delta that needs its parent file" : chd_error_string(e));
        return 0;
    }
    const chd_header *h = chd_get_header(chd);
    ChdDisc *d = calloc(1, sizeof *d);
    if (!d || !h->hunkbytes || h->hunkbytes > (64u << 20)) { chd_close(chd); fclose(f); free(d); fail(err, errlen, "unusable CHD header"); return 0; }
    d->f = f;
    d->chd = chd;
    d->hunk_bytes = h->hunkbytes;
    d->hunk_count = h->totalhunks;
    d->bytes = h->logicalbytes;
    for (int i = 0; i < CACHE_N; i++)
        if (!(d->buf[i] = malloc(d->hunk_bytes))) { chddisc_close(d); fail(err, errlen, "out of memory"); return 0; }

    /* find the volume descriptor */
    static const struct { uint32_t frame, skip; } lay[] = { {2048, 0}, {2448, 0}, {2448, 16}, {2448, 24} };
    int cd = h->unitbytes == 2448;
    for (unsigned i = cd ? 1 : 0; i < (cd ? 4u : 1u); i++) {
        uint8_t pvd[2048];
        d->frame = lay[i].frame; d->skip = lay[i].skip;
        if (!chddisc_read(d, 16, 1, pvd)) { chddisc_close(d); fail(err, errlen, "it is damaged (a block does not decode)"); return 0; }
        if (pvd[0] == 1 && memcmp(pvd + 1, "CD001", 5) == 0) return d;
    }
    chddisc_close(d);
    fail(err, errlen, "it holds no disc (no ISO 9660 volume)");
    return 0;
}

void chddisc_close(ChdDisc *d) {
    if (!d) return;
    if (d->chd) chd_close(d->chd);
    if (d->f) fclose(d->f);       /* libchdr does not close a file it was handed */
    for (int i = 0; i < CACHE_N; i++) free(d->buf[i]);
    free(d);
}

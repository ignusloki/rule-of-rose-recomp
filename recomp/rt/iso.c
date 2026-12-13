/* iso.c — read-only access to the game disc image: an ISO 9660 volume in
 * a plain .iso (2048-byte sectors) or in a CHD (chd.c). */
#include <ctype.h>
#include "iop.h"
#include "plat.h"
#include "chd.h"

static FILE *iso;
static ChdDisc *chd;
static u32 root_lba, root_size;

static void iso_close(void) {
    if (chd) { chddisc_close(chd); chd = 0; iso = 0; }      /* the CHD reader owns its file */
    if (iso) { fclose(iso); iso = 0; }
}

int iso_open(const char *path) {
    iso_close();
    iso = plat_fopen(path, "rb");
    if (!iso) return 0;
    if (chddisc_probe(iso)) {
        char why[200];
        chd = chddisc_open(iso, why, sizeof why);
        if (!chd) { iso = 0; fprintf(stderr, "this CHD cannot be used: %s\n", why); return 0; }
    }
    u8 pvd[2048];
    if (!iso_read(16, 1, pvd) || memcmp(pvd + 1, "CD001", 5) != 0) { iso_close(); return 0; }
    root_lba = rd32(pvd + 156 + 2);
    root_size = rd32(pvd + 156 + 10);
    return 1;
}

int iso_read(u32 lsn, u32 count, void *dst) {
    if (!iso) return 0;
    if (chd) {
        if (chddisc_read(chd, lsn, count, dst)) return 1;
        static int told;
        if (!told) { told = 1; fprintf(stderr, "CHD image: a block at sector %u does not decode (damaged file?)\n", lsn); }
        memset(dst, 0, (size_t)count * 2048);
        return 0;
    }
    if (plat_fseek64(iso, (u64)lsn * 2048) != 0) return 0;
    size_t got = fread(dst, 2048, count, iso);
    if (got < count) memset((u8 *)dst + got * 2048, 0, (count - got) * 2048);   /* past end: zeros */
    return 1;
}

/* Compare a path component with a directory entry name, ignoring case and
 * the ";1" version suffix on either side. */
static int name_eq(const char *want, size_t wn, const u8 *have, size_t hn) {
    while (wn && (want[wn - 1] == '1' || want[wn - 1] == ';') && memchr(want, ';', wn)) { if (want[wn - 1] == ';') { wn--; break; } wn--; }
    const u8 *semi = memchr(have, ';', hn);
    if (semi) hn = (size_t)(semi - have);
    if (hn && have[hn - 1] == '.') hn--;
    if (wn && want[wn - 1] == '.') wn--;
    if (wn != hn) return 0;
    for (size_t i = 0; i < wn; i++) if (toupper((u8)want[i]) != toupper(have[i])) return 0;
    return 1;
}

/* Look up a file by path ("\DIR\FILE.EXT;1", '/' also accepted). */
int iso_find(const char *path, u32 *lsn, u32 *size) {
    if (!iso) return 0;
    u32 dir_lba = root_lba, dir_size = root_size;
    const char *p = path;
    for (;;) {
        while (*p == '\\' || *p == '/') p++;
        if (!*p) return 0;
        const char *e = p;
        while (*e && *e != '\\' && *e != '/') e++;
        int last = (*e == 0);
        u8 *dir = malloc(dir_size + 2048);
        iso_read(dir_lba, (dir_size + 2047) / 2048, dir);
        int found = 0;
        for (u32 off = 0; off < dir_size;) {
            u8 len = dir[off];
            if (len == 0) { off = (off + 2048) & ~2047u; continue; }   /* next sector */
            const u8 *r = dir + off;
            int is_dir = (r[25] & 2) != 0;
            if (r[32] && !(r[32] == 1 && r[33] <= 1) && name_eq(p, (size_t)(e - p), r + 33, r[32]) && is_dir == !last) {
                if (last) { *lsn = rd32(r + 2); *size = rd32(r + 10); free(dir); return 1; }
                dir_lba = rd32(r + 2); dir_size = rd32(r + 10);
                found = 1;
                break;
            }
            off += len;
        }
        free(dir);
        if (!found) return 0;
        p = e;
    }
}

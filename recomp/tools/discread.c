/* discread IMAGE LSN COUNT — write COUNT 2048-byte sectors of a disc image
 * (.iso or .chd) to standard output. The Python tools read CHD images
 * through this (release/ror_build.py, recomp/tools/isoextract.py).
 *
 * Build: cc -O2 -Irecomp/rt -I$LIBCHDR -I$LIBCHDR/include recomp/tools/discread.c recomp/rt/chd.c
 * (Windows: add -municode). Exit status: 0 ok, 1 cannot read, 2 usage. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "chd.h"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <wchar.h>
#endif

static int run(FILE *f, const char *lsn_s, const char *count_s) {
    unsigned long lsn = strtoul(lsn_s, 0, 10), count = strtoul(count_s, 0, 10);
    if (!f) { fprintf(stderr, "discread: cannot open the image\n"); return 1; }
    if (count > (64u << 20) / 2048) { fprintf(stderr, "discread: too many sectors\n"); return 2; }
    unsigned char *buf = calloc(count ? count : 1, 2048);
    if (!buf) return 1;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (chddisc_probe(f)) {
        char err[200];
        ChdDisc *d = chddisc_open(f, err, sizeof err);
        if (!d) { fprintf(stderr, "discread: this CHD cannot be used: %s\n", err); return 1; }
        if (!chddisc_read(d, (uint32_t)lsn, (uint32_t)count, buf)) { fprintf(stderr, "discread: the CHD is damaged (a block does not decode)\n"); return 1; }
        chddisc_close(d);
    } else {
#ifdef _WIN32
        if (_fseeki64(f, (long long)lsn * 2048, SEEK_SET) != 0) return 1;
#else
        if (fseeko(f, (off_t)lsn * 2048, SEEK_SET) != 0) return 1;
#endif
        size_t got = fread(buf, 2048, count, f); (void)got;      /* past the end: zeros */
        fclose(f);
    }
    return fwrite(buf, 2048, count, stdout) == count && fflush(stdout) == 0 ? 0 : 1;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    if (argc != 4) { fprintf(stderr, "usage: discread IMAGE LSN COUNT\n"); return 2; }
    char a[32], b[32];
    snprintf(a, sizeof a, "%ls", argv[2]); snprintf(b, sizeof b, "%ls", argv[3]);
    return run(_wfopen(argv[1], L"rb"), a, b);
}
#else
int main(int argc, char **argv) {
    if (argc != 4) { fprintf(stderr, "usage: discread IMAGE LSN COUNT\n"); return 2; }
    return run(fopen(argv[1], "rb"), argv[2], argv[3]);
}
#endif

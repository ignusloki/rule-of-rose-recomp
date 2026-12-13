/* chd.h — a CHD disc image (MAME's compressed format, as made by chdman
 * createdvd / createcd / createhd) read as 2048-byte sectors. Stands alone:
 * the game, the launcher and recomp/tools/discread.c all use it. */
#ifndef ROR_CHD_H
#define ROR_CHD_H
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct ChdDisc ChdDisc;

/* 1 if the file starts with the CHD signature. Leaves the position at 0. */
int chddisc_probe(FILE *f);

/* Open an image. Takes over f in every case (it is closed here on failure
 * and by chddisc_close otherwise). On failure returns 0 and, if err is
 * given, a short reason that reads after "this CHD cannot be used: ". */
ChdDisc *chddisc_open(FILE *f, char *err, size_t errlen);

/* Read count sectors starting at lsn. Sectors past the end read as zeros.
 * 0 if the image is damaged there. */
int chddisc_read(ChdDisc *d, uint32_t lsn, uint32_t count, void *dst);

void chddisc_close(ChdDisc *d);

#ifdef __cplusplus
}
#endif
#endif

/* Differential tests for the VIF UNPACK shortcuts. No game data required. */
#include <assert.h>
#include "../rt/vif.c"

static void check(u32 code, u32 mask, u32 cl, u32 wl, u32 mode, u32 mem_size) {
    u32 a[4096], b[4096];
    VU va = {.mem = (u8 *)a, .mem_mask = mem_size - 1};
    VU vb = {.mem = (u8 *)b, .mem_mask = mem_size - 1};
    Vif ref = {.cl = cl, .wl = wl, .mode = mode, .mask = mask, .tops = 17,
               .r = {0x11223344, 0x77777777, 0x92345678, 0x34567890},
               .c = {0xfedcba98, 0xabcde, 77, 99}};
    Vif fast = ref;
    memset(a, 0xcc, sizeof a);
    memcpy(b, a, sizeof a);
    /* Unaligned input, with no trailing padding beyond the command payload. */
    u32 bytes = unpack_words(&ref, code & 0x7fffffffu) * 4;
    u8 *buf = malloc(1 + bytes);
    assert(buf);
    for (u32 k = 0; k < bytes; k++) buf[1 + k] = (u8)(k * 73 + code);
    unpack_general(&va, &ref, code, buf + 1);
    do_unpack(&vb, &fast, code, buf + 1);
    assert(!memcmp(a, b, sizeof a));
    assert(!memcmp(&ref, &fast, sizeof ref));
    free(buf);
}

int main(void) {
    for (unsigned fmt = 0x74; fmt <= 0x78; fmt += 4) {
        for (u32 mask = 0; mask < 256; mask++) {
            u32 pattern = 0xe4391b00u | mask;
            u32 cmd = (fmt << 24) | (7u << 16);
            check(cmd | 0x8000, pattern, 1, 1, 0, 0x4000);
            check(cmd | 0x80004000u, pattern, 1, 1, 1, 0x4000);
            check(cmd, pattern, 1, 1, 2, 0x4000);
            check(cmd | 254, pattern, 1, 1, 0, 0x1000);  /* wraps */
            check(cmd, pattern, 2, 1, 0, 0x4000);        /* skip */
            check(cmd, pattern, 1, 3, 0, 0x4000);        /* fill */
            check(cmd, pattern, 2, 2, 0, 0x4000);        /* multiple mask rows */
        }
    }
    check(0x74000000, 0x60606060, 1, 1, 0, 0x1000);     /* count 0 means 256 */
    check(0x780103ff, 0x40404040, 1, 1, 0, 0x4000);     /* exact end */
    check(0x780103ff, 0x80808080, 1, 1, 0, 0x4000);
    check(0x7c000000, 0x55555555, 0, 20, 0, 0x1000);    /* no source data */
    check(0x7c1003fe, 0x55555555, 0, 4, 0, 0x4000);
    check(0x7c100000, 0xaaaaaaaa, 0, 4, 0, 0x4000);
    check(0x7c100000, 0x55555555, 1, 4, 0, 0x4000);
    check(0x750b0000, 0x60606060, 1, 1, 0, 0x4000);    /* narrower input */
    check(0x680b0000, 0x40404040, 1, 1, 0, 0x4000);    /* unmasked */
    puts("VIF UNPACK differential tests passed");
}

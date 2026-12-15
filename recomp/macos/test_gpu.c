/* Offscreen smoke test for the same shaders and library as the player. */
#include "hw/gs_hw.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    if (!hw_start(1)) {
        fprintf(stderr, "No usable hardware GS device\n");
        return 1;
    }
    int rt = hw_rt_create(32, 32);
    int ds = hw_ds_create(32, 32);
    if (rt < 0 || ds < 0) return 1;
    uint32_t pixels[32 * 32] = {0};
    hw_rt_upload(rt, 0, 0, 32, 32, pixels);
    HwState state = {.rt=rt, .ds=ds, .sx1=31, .sy1=31, .cmask=15,
                     .zscale=1.0f / 65535, .zmax=65535, .ztest=1, .zwrite=1};
    HwVertex v[3] = {{.x=2, .y=2}, {.x=30, .y=2}, {.x=2, .y=30}};
    for (int i = 0; i < 3; ++i) {
        v[i].z = v[i].q = 1;
        v[i].r = 240;
        v[i].a = 128;
    }
    hw_draw(&state, v, 3);
    /* A second pass uses source alpha / 128 for dual-source blending. */
    state.blend_mode = HWB_MIX;
    for (int i = 0; i < 3; ++i) {
        v[i].r = 0;
        v[i].g = 160;
        v[i].a = 64;
    }
    hw_draw(&state, v, 3);
    hw_rt_download(rt, 0, 0, 32, 32, pixels);
    uint32_t inside = pixels[6 * 32 + 6], outside = pixels[26 * 32 + 26];
    printf("GS on %s: inside %08x, outside %08x\n", hw_device_name(), inside, outside);
    if (outside || abs((int)(inside & 255) - 120) > 1 ||
        abs((int)(inside >> 8 & 255) - 80) > 1 || (inside >> 16) != 0x4000)
        return 1;
    return 0;
}

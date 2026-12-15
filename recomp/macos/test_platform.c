/* No game data required. Cover guest aliases, restartable stacks and FP state. */
#include "plat.h"
#include "host_simd.h"
#include <assert.h>

static PlatCo *root, *worker;
static int progress;
static void run(void) {
    volatile unsigned canary = 0x7162ac54;
    host_fp_flush();
    for (unsigned i = 0; i < 2000; ++i) {
        ++progress;
        plat_co_switch(worker, root);
        assert(canary == 0x7162ac54 && (host_fp_get() & HOST_FLUSH) == HOST_FLUSH);
    }
    plat_co_jump(root);
}
int main(void) {
    const PlatMap maps[] = {{0, 0x10000, 0}, {0x80000000, 0x10000, 0},
                            {0xa0000000, 0x10000, 0}, {0x70000000, 0x4000, -1}};
    plat_guest_map((void *)MEMBASE, 1ull << 32, maps, 4);
    assert(MEMBASE != 0 && (MEMBASE & 0xffffffffull) == 0);
    volatile u32 *base = (volatile u32 *)HPTR(0);
    volatile u32 *alias = (volatile u32 *)HPTR(0x80000000);
    volatile u32 *second = (volatile u32 *)HPTR(0xa0000000);
    volatile u32 *scratch = (volatile u32 *)HPTR(0x70000000);
    *base = 123;
    assert(*alias == 123 && *second == 123 && !*scratch);
    *second = 42;
    *scratch = 1;
    assert(*base == 42 && *alias == 42);
    root = plat_co_new(0);
    worker = plat_co_new(1 << 20);
    host_fp_set(host_fp_get() & ~HOST_FLUSH);
    for (int n = 0; n < 2; ++n) {
        plat_co_start(worker, run);
        for (int i = 0; i <= 2000; ++i) {
            plat_co_switch(root, worker);
            assert(!(host_fp_get() & HOST_FLUSH));
        }
    }
    assert(progress == 4000);
    plat_co_free(worker);
    plat_co_free(root);
    puts("Darwin memory and coroutine tests passed");
}

/* Darwin guest RAM aliases and the stacks used by the EE scheduler and IPU. */
#include "plat.h"
#include "host_simd.h"
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef GS_HW
/* Mach-O needs definitions for video.c's optional Vulkan profiler counters. */
u64 hw_stat_wait_ns, hw_stat_flushes;
int hw_flush_sites[16], hw_flush_counts[16];
#endif

static void check_vm(kern_return_t kr, const char *what) {
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "%s: %s\n", what, mach_error_string(kr));
        exit(1);
    }
}

#if defined(__aarch64__)
uintptr_t mac_guest_base;
#endif

void plat_guest_map(void *base, u64 total, const PlatMap *maps, int n) {
    /* Reserve the whole fixed range without replacing any pre-existing mapping.
     * Only use OVERWRITE inside this reservation. Unmapped gaps must fault. */
    mach_port_t task = mach_task_self();
    mach_vm_address_t first = (uintptr_t)base;
#if defined(__aarch64__)
    /* The former fixed 64 GiB address can be unavailable on Apple Silicon.
     * Keep all 32 guest address bits intact and reserve the gaps up front. */
    check_vm(mach_vm_map(task, &first, total, 0xffffffffull, VM_FLAGS_ANYWHERE,
                         MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE, VM_PROT_DEFAULT,
                         VM_INHERIT_DEFAULT), "reserve guest memory");
    mac_guest_base = first;
#else
    check_vm(mach_vm_allocate(task, &first, total, VM_FLAGS_FIXED), "reserve guest memory");
    check_vm(mach_vm_protect(task, first, total, FALSE, VM_PROT_NONE), "protect guest gaps");
#endif
    const unsigned page = (unsigned)getpagesize();
    for (int i = 0; i < n; ++i) {
        const PlatMap m = maps[i];
        if (!m.size || (m.offset % page) || (m.size % page) || (u64)m.offset + m.size > total)
            abort();
        mach_vm_address_t at = first + m.offset;
        int alias = -1;
        for (int j = 0; j < i; ++j) {
            if ((u64)m.offset < (u64)maps[j].offset + maps[j].size &&
                (u64)maps[j].offset < (u64)m.offset + m.size) abort();
            if (alias < 0 && m.object >= 0 && m.object == maps[j].object) alias = j;
        }
        if (alias < 0) {
            check_vm(mach_vm_protect(task, at, m.size, FALSE, VM_PROT_READ | VM_PROT_WRITE),
                     "enable guest RAM");
        } else {
            if (maps[alias].size != m.size) abort();
            vm_prot_t cur, max;
            check_vm(mach_vm_remap(task, &at, m.size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                                  task, first + maps[alias].offset, FALSE, &cur, &max, VM_INHERIT_NONE),
                     "mirror guest RAM");
        }
    }
}

/* All coroutines run on the calling thread. context.S saves the ABI-preserved
 * registers and floating-point state, with the previous stack kept in sp. */
struct PlatCo { void *sp, *allocation; size_t length; };
extern void mac_co_swap(void **save_sp, void *next_sp);

PlatCo *plat_co_new(size_t size) {
    PlatCo *co = calloc(1, sizeof *co);
    if (!co) abort();
    if (size) {
        size_t page = (size_t)getpagesize();
        if (size < page || size > SIZE_MAX - 2 * page) abort();
        size = (size + page - 1) & ~(page - 1);
        co->length = page + size;
        co->allocation = mmap(NULL, co->length, PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
        if (co->allocation == MAP_FAILED ||
            mprotect((char *)co->allocation + page, size, PROT_READ | PROT_WRITE)) {
            perror("coroutine stack"); exit(1);
        }
    }
    return co;
}
void plat_co_start(PlatCo *co, void (*entry)(void)) {
    if (!co->allocation) abort();
    uint64_t *top = (uint64_t *)((char *)co->allocation + co->length);
#if defined(__x86_64__)
    /* Eight saved words, then a return address for the fresh C entry.
     * Its first instruction sees rsp aligned to 8 mod 16. */
    uint64_t *s = top - 9;
    memset(s, 0, 9 * sizeof *s);
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    s[0] = host_fp_get() | ((uint64_t)cw << 32);
    s[7] = (uintptr_t)entry;
    s[8] = (uintptr_t)abort;
#elif defined(__aarch64__)
    uint64_t *s = top - 22;
    memset(s, 0, 22 * sizeof *s);
    s[11] = (uintptr_t)entry; /* x30 */
    s[20] = host_fp_get();
#else
#error Unsupported macOS CPU
#endif
    co->sp = s;
}
void plat_co_switch(PlatCo *from, PlatCo *to) { mac_co_swap(&from->sp, to->sp); }
void plat_co_jump(PlatCo *to) { mac_co_swap(NULL, to->sp); abort(); }
void plat_co_free(PlatCo *co) {
    if (!co) return;
    if (co->allocation) munmap(co->allocation, co->length);
    free(co);
}

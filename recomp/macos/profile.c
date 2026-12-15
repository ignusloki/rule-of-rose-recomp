/* Keep I/O out of display and audio callbacks. The renderer can still be
 * active at exit, so only consume rows published before the snapshot. */
#include "profile.h"
#include <mach/mach.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <pthread.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

enum { CAP = 262144 };
typedef struct {
    _Atomic(const char *) name;
    unsigned field;
    uint64_t ns, a, b, c, d;
} Row;
static Row rows[CAP];
static atomic_uint count, current;

unsigned mp_field(void) { return atomic_load_explicit(&current, memory_order_relaxed); }

static void record(unsigned field, const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    if (!field) return;
    unsigned i = atomic_fetch_add_explicit(&count, 1, memory_order_relaxed);
    if (i >= CAP) return;
    Row *r = &rows[i];
    r->field = field;
    r->ns = mp_now();
    r->a = a; r->b = b; r->c = c; r->d = d;
    atomic_store_explicit(&r->name, name, memory_order_release);
}

void mp_event(const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    record(mp_field(), name, a, b, c, d);
}

/* Only sample our own game thread between video callbacks. A sample is a
 * wall-clock observation, not a duration. Keep only offsets into our text
 * section and a single bucket for everything outside it. */
static atomic_uint game_field;
static atomic_bool stopping;
static pthread_t sampler;
static thread_t game;
static uintptr_t text_start;
static unsigned long text_size;
static int sampling;

static void *sample_game(void *unused) {
    unsigned jitter = 1;
    while (!atomic_load(&stopping)) {
        jitter = jitter * 1664525u + 1013904223u;
        usleep(750 + (jitter >> 23));
        unsigned field = atomic_load(&game_field);
        if (!field) continue;
#if defined(__aarch64__)
        arm_thread_state64_t state;
        mach_msg_type_number_t n = ARM_THREAD_STATE64_COUNT;
        kern_return_t kr = thread_get_state(game, ARM_THREAD_STATE64, (thread_state_t)&state, &n);
        uintptr_t pc = kr == KERN_SUCCESS ? arm_thread_state64_get_pc(state) : 0;
#else
        x86_thread_state64_t state;
        mach_msg_type_number_t n = x86_THREAD_STATE64_COUNT;
        kern_return_t kr = thread_get_state(game, x86_THREAD_STATE64, (thread_state_t)&state, &n);
        uintptr_t pc = kr == KERN_SUCCESS ? state.__rip : 0;
#endif
        if (field != atomic_load(&game_field)) continue;
        uintptr_t off = pc - text_start;
        record(field, "hot", off < text_size ? off + 1 : 0, kr, 0, 0);
    }
    return NULL;
}

static void start_sampling(void) {
    text_start = (uintptr_t)getsectiondata(&_mh_execute_header, "__TEXT", "__text", &text_size);
    if (!text_start || !text_size) return;
    mp_event("image", mp_hash((void *)text_start, text_size), text_size, 0, 0);
    game = mach_thread_self();
    sampling = pthread_create(&sampler, NULL, sample_game, NULL) == 0;
    if (!sampling) mach_port_deallocate(mach_task_self(), game);
}

void mp_resume_game(void) {
    if (sampling) atomic_store(&game_field, mp_field());
}

static void finish(void) {
    if (sampling) {
        atomic_store(&stopping, 1);
        pthread_join(sampler, NULL);
        mach_port_deallocate(mach_task_self(), game);
    }
    unsigned n = atomic_exchange(&current, 0) ? atomic_load(&count) : 0;
    if (!n) return;
    fprintf(stderr, "[profile] events %u, capacity %d\n", n, CAP);
    for (unsigned i = 0; i < n && i < CAP; ++i) {
        Row *r = &rows[i];
        const char *name = atomic_load_explicit(&r->name, memory_order_acquire);
        if (name) fprintf(stderr, "[mp] %s %u %llu %llu %llu %llu %llu\n",
                          name, r->field, r->ns, r->a, r->b, r->c, r->d);
    }
}

void mp_tick(uint64_t field, uint64_t pictures, uint64_t skipped, uint64_t prims) {
    static uint64_t first;
    if (sampling) atomic_store(&game_field, 0);
    if (field == 1) {
        const char *start = getenv("ROR_MAC_PROFILE");
        first = start ? strtoull(start, NULL, 10) : 0;
        if (first) atexit(finish);
    }
    if (!first || field < first) return;
    atomic_store_explicit(&current, (unsigned)field, memory_order_relaxed);
    if (field == first && getenv("ROR_MAC_SAMPLE") && atoi(getenv("ROR_MAC_SAMPLE")) == 1)
        start_sampling();
    mp_event("field", mp_cpu(), pictures, skipped, prims);
}

uint64_t mp_hash(const void *pixels, size_t bytes) {
    return crc32(0, pixels, (uInt)bytes);
}

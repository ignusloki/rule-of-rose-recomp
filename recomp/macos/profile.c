/* Keep I/O out of display and audio callbacks. The renderer can still be
 * active at exit, so only consume rows published before the snapshot. */
#include "profile.h"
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

void mp_event(const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    unsigned field = mp_field();
    if (!field) return;
    unsigned i = atomic_fetch_add_explicit(&count, 1, memory_order_relaxed);
    if (i >= CAP) return;
    Row *r = &rows[i];
    r->field = field;
    r->ns = mp_now();
    r->a = a; r->b = b; r->c = c; r->d = d;
    atomic_store_explicit(&r->name, name, memory_order_release);
}

static void finish(void) {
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
    if (field == 1) {
        const char *start = getenv("ROR_MAC_PROFILE");
        first = start ? strtoull(start, NULL, 10) : 0;
        if (first) atexit(finish);
    }
    if (!first || field < first) return;
    atomic_store_explicit(&current, (unsigned)field, memory_order_relaxed);
    mp_event("field", mp_cpu(), pictures, skipped, prims);
}

uint64_t mp_hash(const void *pixels, size_t bytes) {
    return crc32(0, pixels, (uInt)bytes);
}

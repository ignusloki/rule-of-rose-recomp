/* Optional road profiler, linked only by build.py --profile. */
#ifndef ROR_MAC_PROFILE_H
#define ROR_MAC_PROFILE_H
#include <stdint.h>
#include <time.h>

static inline uint64_t mp_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static inline uint64_t mp_cpu(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
void mp_tick(uint64_t field, uint64_t pictures, uint64_t skipped, uint64_t prims);
void mp_resume_game(void);
unsigned mp_field(void);
void mp_event(const char *event, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
uint64_t mp_hash(const void *pixels, size_t bytes);
#endif

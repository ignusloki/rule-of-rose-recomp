/* Host floating-point control and timing for the recompiler and runtime. */
#pragma once
#include <stdint.h>

#if defined(__aarch64__)
#define SSE2NEON_PRECISE_MINMAX 1
#define SSE2NEON_PRECISE_DIV 1
#define SSE2NEON_PRECISE_SQRT 1
#include <sse2neon.h>
static inline uint64_t host_ticks(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
}
static inline void host_pause(void) { __asm__ volatile("yield"); }
static inline unsigned host_fp_get(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, fpcr" : "=r"(v));
    return (unsigned)v;
}
static inline void host_fp_set(unsigned mode) {
    __asm__ volatile("msr fpcr, %0" :: "r"((uint64_t)mode) : "memory");
}
#define HOST_FLUSH (1u << 24)  /* FPCR.FZ */
#define HOST_NEAREST 0u
#else
#include <emmintrin.h>
static inline uint64_t host_ticks(void) { return __builtin_ia32_rdtsc(); }
static inline void host_pause(void) { __builtin_ia32_pause(); }
static inline unsigned host_fp_get(void) { return _mm_getcsr(); }
static inline void host_fp_set(unsigned mode) { _mm_setcsr(mode); }
#define HOST_FLUSH 0x8040u  /* MXCSR.FTZ | MXCSR.DAZ */
#define HOST_NEAREST 0x1f80u
#endif

static inline void host_fp_flush(void) { host_fp_set(host_fp_get() | HOST_FLUSH); }

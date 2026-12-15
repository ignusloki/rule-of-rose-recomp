/* Compare generated Q/P timing with the original one-instruction countdown.
 * This test needs neither generated code nor a disc. */
#include <assert.h>
#define VU_NO_FAST
#include "../rt/vu.c"

static void single(VU *v, Pipe *p, int fl) {
    if ((p->pend & 1) && --p->q_left == 0) q_land(v, p);
    if ((p->pend & 2) && --p->p_left == 0) p_land(v, p);
    if (fl & F_STALLQ) q_land(v, p);
    else if (fl & F_STALLP) p_land(v, p);
}

static void check(u32 q, u32 efu, unsigned gap, int src, int lower, int flags) {
    VU a = {.status = 0x455}, b = a;
    Pipe ref = {.pend = 3, .q_left = q, .p_left = efu, .q_status = 0x20,
                .q_val = {.f = 2}, .p_val = {.f = 3}}, fast = ref;
    u64 elapsed = 0;
    for (unsigned i = 0; i < gap; ++i) {
        single(&a, &ref, 0);
        /* Include a literal whose low word would otherwise use the slow decoder. */
        assert(!vu_elapsed(&elapsed, SRC_VF, i & 1 ? L_SLOW : L_IADD, i & 1 ? F_IBIT : 0));
    }
    if (lower < 0) {                     /* return to interpreter before a read */
        if (elapsed) pend_advance(&b, &fast, 0, elapsed);
    } else {
        single(&a, &ref, flags);
        u64 ticks = vu_elapsed(&elapsed, src, lower, flags);
        assert(ticks == gap + 1 && elapsed == 0);
        pend_advance(&b, &fast, flags, ticks);
    }
    assert(a.q.u == b.q.u && a.p.u == b.p.u && a.status == b.status);
    assert(ref.pend == fast.pend && ref.q_left == fast.q_left && ref.p_left == fast.p_left);
}

int main(void) {
    for (u32 q = 1; q <= 13; ++q)
        for (u32 p = 1; p <= 54; ++p)
            for (unsigned gap = 0; gap <= 55; ++gap) {
                check(q, p, gap, SRC_Q, L_NOP, 0);
                check(q, p, gap, SRC_Q, L_SLOW, F_STALLQ);
                check(q, p, gap, SRC_VF, L_SLOW, F_STALLP);
                check(q, p, gap, SRC_VF, L_SLOW, 0);
                check(q, p, gap, SRC_VF, L_FSAND, 0);
                check(q, p, gap, SRC_VF, L_SLOWF, 0);
                check(q, p, gap, SRC_VF, L_XGKICK, 0);
                check(q, p, gap, SRC_VF, -1, 0);
            }
    puts("VU delayed-result tests passed");
}

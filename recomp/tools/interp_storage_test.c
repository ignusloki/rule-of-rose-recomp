/* No game or graphics device required. See recomp/macos/PROFILE.md. */
#include <assert.h>
#include "../rt/gs.c"

int g_gif_path;

/* The game can keep recording through missed publications. Hold on to
 * pointers like the presenter and key workers until their slot is reused. */
static void check_package(const Pkg *p) {
    if (!p->n) return;
    const PPrim *q = p->p;
    HwVertex v[6];
    assert(q->cur == p->draws.data[p->n - 1].v);
    assert(q->prev == p->previous);
    hwp_vtx(p, q, 0.5f, v);
    for (int j = 0; j < q->n; j++) {
        assert(q->cur[j].x == (float)p->seq + j);
        assert(q->prev[j].x == (float)p->seq + j - 1);
        assert(v[j].x == (float)p->seq + j - 0.5f);
    }
}

int main(void) {
    HwState h = {0};
    PPrim views[4] = {0};
    int published = 0;
    for (int frame = 1; frame <= 64; frame++) {
        int n = (frame & 1) ? 3 : 6, count = frame * 160;
        HwVertex v[6] = {0};
        for (int j = 0; j < n; j++) v[j].x = (float)frame + j;
        for (int i = 0; i < count; i++) hwi_record(&h, v, n);
        hwi_reserve_vertices(count * n);
        for (int j = 0; j < n; j++) hwi_fixv[j].x = v[j].x - 1;
        if (frame > 1) assert(hwi_prev[hwi_nprev - 1].v[0].x == frame - 1);
        for (int k = 0; k < 4; k++) check_package(&hwp_pkg[k]);

        Pkg *p = NULL;
        if (frame % 9 < 5) {
            int k = published++ % 4;
            p = &hwp_pkg[k];
            p->seq = frame; p->n = count; p->p = &views[k];
            *p->p = (PPrim){ .paired = 1, .mid = -1, .n = n,
                            .cur = hwi_cur[count - 1].v, .prev = hwi_fixv };
        }
        hwi_advance(p);
        for (int k = 0; k < 4; k++) check_package(&hwp_pkg[k]);
    }
    puts("Interpolation storage tests passed");
}

/* pack-seq-test: the backend's table pass (glassine-epd-pass.c: epd_pass_run, the real wlroots GLES
 * renderer with our patches) with the packed pass on and off, through the sequences the backend
 * runs, byte for byte after every step: banded frames (T 8) with the target ring of two, the quiet
 * true frame over band.pend, T 8 -> 0 (the accepted picture is let go, pend stays) and back, a page
 * frame (no band), the whole-picture frame. The decisions around the pass (ring, pend, the
 * accepted picture) are the backend's, written out here.
 * pack-seq-test [TRIALS]; RENDER_NODE (default /dev/dri/renderD128); exit 77: no usable GPU */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/dma-buf.h>
#include <drm_fourcc.h>
#include <gbm.h>
#include <pixman.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/dmabuf.h>
#include <wlr/render/gles2.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/util/log.h>
#include "../sway/glassine-epd-pass.h"

static int W = 256, H = 64;
static struct gbm_device *gbm;

struct tb { struct wlr_buffer base; struct gbm_bo *bo; struct wlr_dmabuf_attributes a; };
static void tb_destroy(struct wlr_buffer *b) { struct tb *t = wl_container_of(b, t, base); wlr_dmabuf_attributes_finish(&t->a); gbm_bo_destroy(t->bo); free(t); }
static bool tb_dmabuf(struct wlr_buffer *b, struct wlr_dmabuf_attributes *a) { struct tb *t = wl_container_of(b, t, base); *a = t->a; return true; }
static const struct wlr_buffer_impl tb_impl = { .destroy = tb_destroy, .get_dmabuf = tb_dmabuf };

static struct tb *tb_new(void)
{
    struct gbm_bo *bo = gbm_bo_create(gbm, W, H, GBM_FORMAT_R8, GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
    if (!bo) { fprintf(stderr, "no R8 LINEAR gbm bo\n"); exit(77); }
    struct tb *t = calloc(1, sizeof *t);
    t->bo = bo;
    t->a = (struct wlr_dmabuf_attributes){ .width = W, .height = H, .format = DRM_FORMAT_R8, .modifier = DRM_FORMAT_MOD_LINEAR,
                                           .n_planes = 1, .offset[0] = gbm_bo_get_offset(bo, 0), .stride[0] = gbm_bo_get_stride_for_plane(bo, 0),
                                           .fd[0] = gbm_bo_get_fd(bo) };
    wlr_buffer_init(&t->base, &tb_impl, W, H);
    return t;
}

static void tb_io(struct tb *t, uint8_t *bytes, bool write)
{
    uint32_t stride = t->a.stride[0];
    size_t len = (size_t)stride * H;
    uint8_t *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, t->a.fd[0], 0);
    if (m == MAP_FAILED) { perror("mmap dma-buf"); exit(77); }
    struct dma_buf_sync sy = { .flags = DMA_BUF_SYNC_START | (write ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ) };
    ioctl(t->a.fd[0], DMA_BUF_IOCTL_SYNC, &sy);
    for (int y = 0; y < H; y++) {
        if (write) memcpy(m + (size_t)y * stride, bytes + (size_t)y * W, W);
        else memcpy(bytes + (size_t)y * W, m + (size_t)y * stride, W);
    }
    sy.flags = DMA_BUF_SYNC_END | (write ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ);
    ioctl(t->a.fd[0], DMA_BUF_IOCTL_SYNC, &sy);
    munmap(m, len);
}

static uint32_t rs = 777;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

/* the backend's state around the pass, one world */
struct world {
    struct epd_pass pass;
    struct tb *src, *L[2];
    int cur;                         /* the target the next pass draws */
    struct wlr_buffer *acc;          /* the accepted picture (NULL: none) */
    int t;
    pixman_region32_t pend, miss[2]; /* band.pend; what each target missed */
};

static void w_init(struct world *w, struct wlr_renderer *r, bool pack)
{
    memset(w, 0, sizeof *w);
    epd_pass_init(&w->pass, r, pack);
    w->src = tb_new();
    w->L[0] = tb_new();
    w->L[1] = tb_new();
    uint8_t *z = calloc(1, (size_t)W * H);
    tb_io(w->L[0], z, true);
    tb_io(w->L[1], z, true);
    free(z);
    pixman_region32_init(&w->pend);
    for (int i = 0; i < 2; i++) pixman_region32_init_rect(&w->miss[i], 0, 0, W, H);
}

/* lut_pass: damage + what the target missed; banded as asked */
static void w_pass(struct world *w, const pixman_region32_t *dmg, bool banded)
{
    int c = w->cur, o = !c;
    pixman_region32_t reg;
    pixman_region32_init(&reg);
    pixman_region32_union(&reg, &w->miss[c], dmg);
    pixman_region32_clear(&w->miss[c]);
    pixman_region32_union(&w->miss[o], &w->miss[o], dmg);
    if (!epd_pass_run(&w->pass, &w->src->base, &w->L[c]->base, w->acc, w->t, banded, &reg)) { fprintf(stderr, "pass failed\n"); exit(1); }
    pixman_region32_fini(&reg);
    if (w->t > 0) w->acc = &w->L[c]->base;
    w->cur = o;
}

static void w_frame(struct world *w, const pixman_region32_t *dmg, bool page)
{
    w_pass(w, dmg, !page);
    if (w->t > 0) {
        if (page) pixman_region32_subtract(&w->pend, &w->pend, dmg);
        else pixman_region32_union(&w->pend, &w->pend, dmg);
    }
}

static void w_true(struct world *w)       /* band_quiet */
{
    if (!pixman_region32_not_empty(&w->pend)) return;
    pixman_region32_t p;
    pixman_region32_init(&p);
    pixman_region32_copy(&p, &w->pend);
    w_pass(w, &p, false);
    pixman_region32_clear(&w->pend);
    pixman_region32_fini(&p);
}

static void w_whole(struct world *w)      /* lut_frame_whole */
{
    pixman_region32_t all;
    pixman_region32_init_rect(&all, 0, 0, W, H);
    w_pass(w, &all, false);
    pixman_region32_clear(&w->pend);
    pixman_region32_fini(&all);
}

static void w_set_t(struct world *w, int t)   /* band_set: the accepted picture is let go */
{
    if (t == w->t) return;
    w->t = t;
    w->acc = NULL;
}

int main(int argc, char **argv)
{
    int trials = argc > 1 ? atoi(argv[1]) : 30;
    wlr_log_init(WLR_ERROR, NULL);
    const char *node = getenv("RENDER_NODE") ? getenv("RENDER_NODE") : "/dev/dri/renderD128";
    int fd = open(node, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror(node); return 77; }
    gbm = gbm_create_device(fd);
    struct wlr_renderer *r = wlr_gles2_renderer_create_with_drm_fd(fd);
    if (!r) { fprintf(stderr, "no GLES renderer\n"); return 77; }
    long cmp = 0, bad = 0;
    unsigned npk = 0, npl = 0;
    for (int tr = 0; tr < trials; tr++) {
        W = tr % 2 ? 256 : 1404;
        H = tr % 2 ? 64 : 24;
        uint8_t *S = malloc((size_t)W * H), *a = malloc((size_t)W * H), *b = malloc((size_t)W * H), lut[256];
        int kind = rnd() % 3;
        for (int i = 0; i < 256; i++) lut[i] = kind == 0 ? rnd() : kind == 1 ? i : (uint8_t)(255.0 * __builtin_pow(i / 255.0, 1.8) + 0.5);
        if (kind == 0) for (int i = 0; i < 256; i++) lut[i] = i * 3 / 4 + rnd() % 20;       /* near-monotone: the band bites */
        uint8_t lutbuf[256];
        memcpy(lutbuf, lut, 256);
        wlr_gles2_renderer_glassine_set_lut(r, lutbuf);
        struct world w[2];
        w_init(&w[0], r, false);
        w_init(&w[1], r, true);
        for (size_t i = 0; i < (size_t)W * H; i++) S[i] = rnd() % 3 ? 0xff : rnd();
        tb_io(w[0].src, S, true);
        tb_io(w[1].src, S, true);
        const char *names[] = { "banded", "true", "T0", "T8", "page", "whole" };
        int steps = 24 + rnd() % 20;
        for (int st = 0; st < steps + 1; st++) {
            int op = st == 0 ? 3 : st == 1 ? 5 : rnd() % 12;
            op = op < 6 ? 0 : op < 8 ? 1 : op == 8 ? 2 : op == 9 ? 3 : op == 10 ? 4 : 5;
            if (st == 0) op = 3;
            if (st == 1) op = 5;
            pixman_region32_t d;
            pixman_region32_init(&d);
            int nb = 1 + rnd() % 5;
            for (int i = 0; i < nb; i++) {
                int x = rnd() % W, y = rnd() % H, ww = 1 + rnd() % (W / 3), hh = 1 + rnd() % (H / 2);
                if (x + ww > W) ww = W - x;
                if (y + hh > H) hh = H - y;
                pixman_region32_union_rect(&d, &d, x, y, ww, hh);
            }
            if (op == 0 || op == 4) {       /* the picture changes inside the damage: by a little (the band holds it) or a lot */
                int nr;
                const pixman_box32_t *bx = pixman_region32_rectangles(&d, &nr);
                int big = rnd() % 4 == 0;
                for (int i = 0; i < nr; i++)
                    for (int y = bx[i].y1; y < bx[i].y2; y++)
                        for (int x = bx[i].x1; x < bx[i].x2; x++) {
                            uint8_t *p = &S[(size_t)y * W + x];
                            *p = big ? rnd() : (uint8_t)(*p + (int)(rnd() % 9) - 4);
                        }
                tb_io(w[0].src, S, true);
                tb_io(w[1].src, S, true);
            }
            if (getenv("SEQ_DEBUG") && *getenv("SEQ_DEBUG") && tr == 0) {
                int nr; const pixman_box32_t *bx = pixman_region32_rectangles(&d, &nr);
                fprintf(stderr, "step %d %s T %d acc %s pend %d:", st, names[op], w[1].t, w[1].acc ? "yes" : "no", pixman_region32_not_empty(&w[1].pend));
                for (int i = 0; i < nr; i++) fprintf(stderr, " [%d,%d %d,%d]", bx[i].x1, bx[i].y1, bx[i].x2, bx[i].y2);
                fprintf(stderr, "\n");
            }
            for (int k = 0; k < 2; k++) {
                switch (op) {
                case 0: w_frame(&w[k], &d, false); break;
                case 1: w_true(&w[k]); break;
                case 2: w_set_t(&w[k], 0); break;
                case 3: w_set_t(&w[k], 8); break;
                case 4: w_frame(&w[k], &d, true); break;
                case 5: w_whole(&w[k]); break;
                }
            }
            for (int l = 0; l < 2; l++) {
                tb_io(w[0].L[l], a, false);
                tb_io(w[1].L[l], b, false);
                for (size_t i = 0; i < (size_t)W * H; i++) {
                    cmp++;
                    if (a[i] != b[i] && bad++ < 10)
                        fprintf(stderr, "trial %d step %d (%s) target %d (%zu,%zu): plain %u packed %u\n", tr, st, names[op], l, i % W, i / W, a[i], b[i]);
                }
            }
            pixman_region32_fini(&d);
        }
        free(S); free(a); free(b);
        npk += w[1].pass.n_packed;
        npl += w[1].pass.n_plain;
        for (int k = 0; k < 2; k++) epd_pass_finish(&w[k].pass);
    }
    /* a scroll with odd edges and band.pend never cleared: every pass is packed */
    {
        W = 1404; H = 40;
        struct world w[2];
        w_init(&w[0], r, false);
        w_init(&w[1], r, true);
        uint8_t *S = malloc((size_t)W * H), *a = malloc((size_t)W * H), *b = malloc((size_t)W * H);
        for (size_t i = 0; i < (size_t)W * H; i++) S[i] = rnd();
        for (int k = 0; k < 2; k++) { w_set_t(&w[k], 8); w_whole(&w[k]); }
        pixman_region32_t d;
        pixman_region32_init_rect(&d, 3, 5, 997, 31);           /* 3..1000: edges in texels */
        for (int f = 0; f < 30; f++) {
            for (int y = 5; y < 36; y++) for (int x = 3; x < 1000; x++) S[(size_t)y * W + x] += (uint8_t)(rnd() % 7);
            tb_io(w[0].src, S, true);
            tb_io(w[1].src, S, true);
            for (int k = 0; k < 2; k++) w_frame(&w[k], &d, false);
            for (int l = 0; l < 2; l++) {
                tb_io(w[0].L[l], a, false);
                tb_io(w[1].L[l], b, false);
                for (size_t i = 0; i < (size_t)W * H; i++) { cmp++; if (a[i] != b[i] && bad++ < 10) fprintf(stderr, "scroll frame %d (%zu,%zu): %u vs %u\n", f, i % W, i / W, a[i], b[i]); }
            }
        }
        if (w[1].pass.n_plain || w[1].pass.n_packed < 31) { fprintf(stderr, "scroll: packed %u plain %u\n", w[1].pass.n_packed, w[1].pass.n_plain); bad++; }
        printf("scroll: packed %u, plain %u\n", w[1].pass.n_packed, w[1].pass.n_plain);
        pixman_region32_fini(&d);
        free(S); free(a); free(b);
    }
    printf("%ld bytes compared, %ld different; passes packed %u, plain %u\n", cmp, bad, npk, npl);
    if (!npk) return 1;
    return bad ? 1 : 0;
}

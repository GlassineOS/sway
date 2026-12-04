/* fold-test: the grey output's two ways to the same picture, with the real wlroots GLES renderer
 * (our patches) on an R8 dma-buf target:
 *   old   composite into an R8 buffer (the grey q), then the backend's table pass over the damage
 *         (glassine-epd-pass.c, packed) into a second buffer;
 *   fold  composite straight into one R8 buffer with the table inside the shaders (wlroots 0012).
 * (The old way's whole-target clear is drawn as a rect: glClear writes the colour's red byte, which is
 * q only for black and white; the fold's clear writes the table over q, as its rects do.)
 * A scene of layers (a full-target clear, rects, ARGB and XRGB textures, opaque and translucent,
 * over each other) is drawn with partial damage in steps, with the table changing mid-run (the
 * fold redraws the whole scene then, the old way passes the whole buffer). After every step both
 * pictures are compared byte for byte. A pixel is "opaque" if the topmost layer that touches it
 * with any alpha is fully opaque, else "blended" (the CPU decides it from the layer list).
 * Fails (exit 1) on any difference at an opaque pixel (luminance: but a table index off by one), and with the identity table on a blended
 * pixel off by more than 1; prints the blended pixels' difference otherwise.
 * GLASSINE_EPD_GREY_LUM=1: the luminance formula, else luma (it is read once: run both).
 * fold-test [TRIALS]; RENDER_NODE (default /dev/dri/renderD128); exit 77: no usable GPU */
#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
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
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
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

static void tb_read(struct tb *t, uint8_t *bytes)
{
    uint32_t stride = t->a.stride[0];
    size_t len = (size_t)stride * H;
    uint8_t *m = mmap(NULL, len, PROT_READ, MAP_SHARED, t->a.fd[0], 0);
    if (m == MAP_FAILED) { perror("mmap dma-buf"); exit(77); }
    struct dma_buf_sync sy = { .flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
    ioctl(t->a.fd[0], DMA_BUF_IOCTL_SYNC, &sy);
    for (int y = 0; y < H; y++) memcpy(bytes + (size_t)y * W, m + (size_t)y * stride, W);
    sy.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    ioctl(t->a.fd[0], DMA_BUF_IOCTL_SYNC, &sy);
    munmap(m, len);
}

static uint32_t rs = 4242;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

enum { RECT, ARGB, XRGB };
#define MAXL 9
struct layer {
    int kind;
    int x, y, w, h;
    uint8_t col[4];                  /* RECT: premultiplied r, g, b, a */
    uint8_t *px;                     /* ARGB, XRGB: w * h * 4, B G R A, premultiplied */
    struct wlr_texture *tex;
};

static void layer_free(struct layer *l)
{
    if (l->tex) wlr_texture_destroy(l->tex);
    free(l->px);
    memset(l, 0, sizeof *l);
}

static void layer_make(struct wlr_renderer *r, struct layer *l, int kind, bool opaque)
{
    layer_free(l);
    l->kind = kind;
    l->w = 1 + rnd() % (W / 2);
    l->h = 1 + rnd() % (H / 2);
    l->x = rnd() % (W - l->w + 1);
    l->y = rnd() % (H - l->h + 1);
    int a = opaque ? 255 : rnd() % 4 == 0 ? 255 : rnd() % 256;
    if (kind == RECT) {
        uint8_t c[3] = { rnd(), rnd(), rnd() };
        if (rnd() % 3 == 0) c[1] = c[2] = c[0];                 /* neutral ones */
        for (int i = 0; i < 3; i++) l->col[i] = (c[i] * a + 127) / 255;
        l->col[3] = a;
        return;
    }
    l->px = malloc((size_t)l->w * l->h * 4);
    for (int i = 0; i < l->w * l->h; i++) {
        int ta = kind == XRGB ? 255 : opaque ? 255 : rnd() % 3 == 0 ? 255 : rnd() % 256;
        for (int k = 0; k < 3; k++) l->px[i * 4 + k] = kind == XRGB ? rnd() : ((uint8_t)rnd() * ta + 127) / 255;
        l->px[i * 4 + 3] = kind == XRGB ? 0 : ta;
    }
    l->tex = wlr_texture_from_pixels(r, kind == XRGB ? DRM_FORMAT_XRGB8888 : DRM_FORMAT_ARGB8888, l->w * 4, l->w, l->h, l->px);
    if (!l->tex) { fprintf(stderr, "no texture\n"); exit(77); }
}

/* the layer's alpha (0..255) at an absolute pixel, -1: not covered */
static int layer_alpha(const struct layer *l, int x, int y)
{
    if (x < l->x || y < l->y || x >= l->x + l->w || y >= l->y + l->h) return -1;
    if (l->kind == RECT) return l->col[3];
    return l->kind == XRGB ? 255 : l->px[((y - l->y) * l->w + (x - l->x)) * 4 + 3];
}

static bool draw_layer(struct wlr_render_pass *p, const struct layer *l, const pixman_region32_t *clip)
{
    bool opaque = l->kind == XRGB || (l->kind == RECT && l->col[3] == 255);
    if (l->kind == RECT) {
        wlr_render_pass_add_rect(p, &(struct wlr_render_rect_options){
            .box = { l->x, l->y, l->w, l->h }, .color = { l->col[0] / 255.0f, l->col[1] / 255.0f, l->col[2] / 255.0f, l->col[3] / 255.0f },
            .clip = clip, .blend_mode = opaque ? WLR_RENDER_BLEND_MODE_NONE : WLR_RENDER_BLEND_MODE_PREMULTIPLIED });
    } else {
        wlr_render_pass_add_texture(p, &(struct wlr_render_texture_options){
            .texture = l->tex, .dst_box = { l->x, l->y, l->w, l->h }, .clip = clip, .filter_mode = WLR_SCALE_FILTER_NEAREST,
            .blend_mode = l->kind == XRGB ? WLR_RENDER_BLEND_MODE_NONE : WLR_RENDER_BLEND_MODE_PREMULTIPLIED });
    }
    return true;
}

/* the scene over clip (NULL: the clear alone is drawn with no clip, as the scene's first frame does: the
 * glClear path; the rest is clipped to the whole target) */
static void render_scene(struct wlr_renderer *r, struct tb *t, const uint8_t bg, const struct layer *ly, int n, const pixman_region32_t *clip, bool whole)
{
    struct wlr_render_pass *p = wlr_renderer_begin_buffer_pass(r, &t->base, NULL);
    if (!p) { fprintf(stderr, "no pass\n"); exit(1); }
    pixman_region32_t all;
    pixman_region32_init_rect(&all, 0, 0, W, H);
    wlr_render_pass_add_rect(p, &(struct wlr_render_rect_options){
        .box = { 0, 0, W, H }, .color = { bg / 255.0f, bg / 255.0f, bg / 255.0f, 1.0f }, .clip = whole ? NULL : clip,
        .blend_mode = WLR_RENDER_BLEND_MODE_NONE });
    for (int i = 0; i < n; i++) draw_layer(p, &ly[i], whole ? &all : clip);
    pixman_region32_fini(&all);
    if (!wlr_render_pass_submit(p)) { fprintf(stderr, "submit failed\n"); exit(1); }
}

static void make_table(uint8_t *lut, int kind)
{
    for (int i = 0; i < 256; i++)
        lut[i] = kind == 0 ? rnd() : kind == 1 ? i : kind == 2 ? (uint8_t)(255.0 * pow(i / 255.0, 1.8) + 0.5) : (uint8_t)(255 - i);
}

int main(int argc, char **argv)
{
    int trials = argc > 1 ? atoi(argv[1]) : 40;
    wlr_log_init(WLR_ERROR, NULL);
    const char *node = getenv("RENDER_NODE") ? getenv("RENDER_NODE") : "/dev/dri/renderD128";
    int fd = open(node, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror(node); return 77; }
    gbm = gbm_create_device(fd);
    struct wlr_renderer *r = wlr_gles2_renderer_create_with_drm_fd(fd);
    if (!r) { fprintf(stderr, "no GLES renderer\n"); return 77; }
    const char *lum = getenv("GLASSINE_EPD_GREY_LUM");
    bool luminance = lum && *lum && strcmp(lum, "0");
    long opx = 0, odiff = 0, bpx = 0, bdiff = 0, bmax = 0, idbad = 0;
    int omax = 0;
    long ostep = 0;
    long kpx[4] = { 0 }, kdiff[4] = { 0 }, kmax[4] = { 0 }, kodiff[4] = { 0 }, komax[4] = { 0 };
    unsigned npack = 0, nplain = 0;
    for (int tr = 0; tr < trials; tr++) {
        static const int sz[3][2] = { { 256, 64 }, { 1404, 24 }, { 100, 40 } };
        W = sz[tr % 3][0];
        H = sz[tr % 3][1];
        size_t n = (size_t)W * H;
        int tk = (tr / 3) % 4;                                   /* random, identity, gamma, inverted */
        uint8_t lut[256];
        make_table(lut, tk);
        struct tb *Q = tb_new(), *L = tb_new(), *F = tb_new();   /* old: q, table pass; fold */
        struct epd_pass pass;
        epd_pass_init(&pass, r, true);
        struct layer ly[MAXL] = { 0 };
        int nl = 3 + rnd() % (MAXL - 3);
        uint8_t bg = rnd();
        for (int i = 0; i < nl; i++) layer_make(r, &ly[i], rnd() % 3, rnd() % 3 == 0);
        wlr_gles2_renderer_glassine_set_lut(r, lut);
        uint8_t *a = malloc(n), *b = malloc(n);
        int steps = 20 + rnd() % 20;
        for (int st = 0; st <= steps; st++) {
            pixman_region32_t dmg;
            pixman_region32_init(&dmg);
            bool whole = st == 0, newtable = !whole && rnd() % 10 == 0;
            if (newtable) {
                make_table(lut, tk == 0 ? 0 : tk);
                wlr_gles2_renderer_glassine_set_lut(r, lut);
                whole = true;
            } else if (!whole) {
                int i = rnd() % nl;
                pixman_region32_union_rect(&dmg, &dmg, ly[i].x, ly[i].y, ly[i].w, ly[i].h);
                if (rnd() % 4 == 0) bg = rnd(), pixman_region32_union_rect(&dmg, &dmg, 0, 0, W, H);
                else layer_make(r, &ly[i], rnd() % 3, rnd() % 3 == 0);
                pixman_region32_union_rect(&dmg, &dmg, ly[i].x, ly[i].y, ly[i].w, ly[i].h);
            }
            if (whole) pixman_region32_union_rect(&dmg, &dmg, 0, 0, W, H);
            /* old: q, then the table pass over the damage */
            wlr_gles2_renderer_glassine_fold(r, false);
            render_scene(r, Q, bg, ly, nl, &dmg, false);       /* (never the clear: it writes the colour's red byte, not q) */
            if (!epd_pass_run(&pass, &Q->base, &L->base, &dmg)) { fprintf(stderr, "table pass failed\n"); return 1; }
            /* fold */
            wlr_gles2_renderer_glassine_fold(r, true);
            render_scene(r, F, bg, ly, nl, &dmg, whole);
            wlr_gles2_renderer_glassine_fold(r, false);
            tb_read(L, a);
            tb_read(F, b);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    bool blended = false;
                    for (int i = 0; i < nl; i++) {
                        int al = layer_alpha(&ly[i], x, y);
                        if (al == 255) blended = false;
                        else if (al > 0) blended = true;
                    }
                    int d = abs((int)a[(size_t)y * W + x] - (int)b[(size_t)y * W + x]);
                    if (!blended) {
                        opx++;
                        if (d) {
                            /* luminance: the stored q is rounded by the hardware, the fold's by floor(x * 255 + 0.5): a pixel
                             * a tie falls on gets the table's value one index off. Anything but that fails */
                            int va = a[(size_t)y * W + x], vb = b[(size_t)y * W + x];
                            bool step = false;
                            for (int k = 0; luminance && k < 255; k++)
                                if ((va == lut[k] && vb == lut[k + 1]) || (vb == lut[k] && va == lut[k + 1])) step = true;
                            if (step) { ostep++; continue; }
                            if (odiff++ < 12) fprintf(stderr, "OPAQUE trial %d step %d (%d,%d) table %d: old %u fold %u\n", tr, st, x, y, tk, va, vb);
                            if (d > omax) omax = d;
                            kodiff[tk]++;
                            if (d > komax[tk]) komax[tk] = d;
                        }
                    } else {
                        bpx++;
                        kpx[tk]++;
                        if (d) { bdiff++; kdiff[tk]++; }
                        if (d > bmax) bmax = d;
                        if (d > kmax[tk]) kmax[tk] = d;
                        if (tk == 1 && d > 1) idbad++;
                    }
                }
            pixman_region32_fini(&dmg);
        }
        npack += pass.n_packed;
        nplain += pass.n_plain;
        epd_pass_finish(&pass);
        for (int i = 0; i < nl; i++) layer_free(&ly[i]);
        free(a); free(b);
        wlr_buffer_drop(&Q->base);
        wlr_buffer_drop(&L->base);
        wlr_buffer_drop(&F->base);
    }
    static const char *kn[4] = { "random", "identity", "gamma 1.8", "inverted" };
    printf("grey formula: %s\n", luminance ? "luminance" : "luma");
    printf("opaque pixels:  %ld compared, %ld different beyond that (max %d)\n", opx, odiff, omax);
    if (luminance) printf("  of those, one table index off (the store's rounding of q): %ld\n", ostep);
    printf("blended pixels: %ld compared, %ld different (max %ld)\n", bpx, bdiff, bmax);
    for (int k = 0; k < 4; k++) printf("  opaque, %-9s table: %ld different, max %ld\n", kn[k], kodiff[k], komax[k]);
    for (int k = 0; k < 4; k++) printf("  blended, %-9s table: %ld compared, %ld different, max %ld\n", kn[k], kpx[k], kdiff[k], kmax[k]);
    printf("table passes: packed %u, plain %u\n", npack, nplain);
    if (odiff) return 1;
    if (idbad) { fprintf(stderr, "identity table: %ld blended pixels off by more than 1\n", idbad); return 1; }
    return 0;
}

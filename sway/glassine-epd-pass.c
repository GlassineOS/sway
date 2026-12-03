/* The grey output's table pass (gamma table, dead band): src through the table into dst over a
 * region, plain (a byte a fragment) or on 4-pixel RGBA8 views (glassine-epd-pass.h). */
#define _GNU_SOURCE
#include <stdlib.h>
#include <pixman.h>
#include <drm_fourcc.h>
#include <wayland-server-core.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/dmabuf.h>
#include <wlr/render/gles2.h>
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/util/log.h>
#include "glassine-epd-pass.h"

/* ---- the pack pass ---------------------------------------------------------------------
 * The table pass reads and writes R8 buffers, a byte a fragment. A LINEAR R8 buffer whose
 * width and stride are multiples of 4 is also an ABGR8888 buffer of a quarter of the
 * width (bytes 0..3 = R, G, B, A = four neighbouring pixels): the pass then runs on those
 * views (wlroots 0011, grey 5), four bytes a fragment, each through the table and the
 * band exactly as the plain pass does. A rect is split at the texels: the whole ones in
 * between are drawn as they are, a texel an edge cuts with a colour mask of the pixels in the
 * rect, so nothing outside the region is written. The plain pass runs only when a view
 * cannot be made or imported. */
struct pack_view {
    struct wlr_buffer base;
    struct wlr_dmabuf_attributes attr;
    struct wlr_buffer *src;
    struct wl_listener src_destroy;
    struct wl_list link;
};

static void pack_view_destroy(struct wlr_buffer *b)
{
    struct pack_view *v = wl_container_of(b, v, base);
    wl_list_remove(&v->link);
    wl_list_remove(&v->src_destroy.link);
    wlr_dmabuf_attributes_finish(&v->attr);
    free(v);
}

static bool pack_view_get_dmabuf(struct wlr_buffer *b, struct wlr_dmabuf_attributes *a)
{
    struct pack_view *v = wl_container_of(b, v, base);
    *a = v->attr;
    return true;
}

static const struct wlr_buffer_impl pack_view_impl = { .destroy = pack_view_destroy, .get_dmabuf = pack_view_get_dmabuf };

static void pack_src_destroyed(struct wl_listener *l, void *data)
{
    struct pack_view *v = wl_container_of(l, v, src_destroy);
    wl_list_remove(&v->link);           /* (not found by a new buffer at the same address) */
    wl_list_init(&v->link);
    wl_list_remove(&v->src_destroy.link);
    wl_list_init(&v->src_destroy.link);
    wlr_buffer_drop(&v->base);
}

static struct pack_view *pack_view_get(struct epd_pass *be, struct wlr_buffer *src)
{
    struct pack_view *v;
    wl_list_for_each(v, &be->views, link) if (v->src == src) return v;
    struct wlr_dmabuf_attributes a;
    if (!wlr_buffer_get_dmabuf(src, &a) || a.n_planes != 1 || a.format != DRM_FORMAT_R8 || a.modifier != DRM_FORMAT_MOD_LINEAR ||
        a.width % 4 || a.stride[0] % 4 || a.offset[0] % 4) return NULL;
    v = calloc(1, sizeof(*v));
    if (!v) return NULL;
    if (!wlr_dmabuf_attributes_copy(&v->attr, &a)) { free(v); return NULL; }
    v->attr.format = DRM_FORMAT_ABGR8888;
    v->attr.width = a.width / 4;
    wlr_buffer_init(&v->base, &pack_view_impl, v->attr.width, a.height);
    v->src = src;
    v->src_destroy.notify = pack_src_destroyed;
    wl_signal_add(&src->events.destroy, &v->src_destroy);
    wl_list_insert(&be->views, &v->link);
    return v;
}

/* the pass over reg (pixels) from src into dst, the dead band against acc (NULL: none).
 * Each rect is split at the 4-pixel texels: the whole texels in between are drawn as they
 * are, the texel at an edge that only partly lies in the rect with a colour mask of the
 * channels (pixels) that do, so no pixel outside reg is ever written.
 * false: not done, nothing drawn (the plain pass runs); true: done, *ok is whether it worked */
static bool pass_pack(struct epd_pass *be, struct wlr_buffer *src, struct wlr_buffer *dst, struct wlr_buffer *acc, int t, bool banded,
                      const pixman_region32_t *reg, bool *ok)
{
    if (!be->pack_on || be->pack_failed || pixman_region32_empty((pixman_region32_t *)reg)) return false;
    pixman_region32_t pk[16];           /* texel columns by the mask: 15 whole texels, 1..14 the edge ones */
    for (int m = 0; m < 16; m++) pixman_region32_init(&pk[m]);
    int nr;
    const pixman_box32_t *b = pixman_region32_rectangles((pixman_region32_t *)reg, &nr);
    for (int i = 0; i < nr; i++) {
        int x1 = b[i].x1, x2 = b[i].x2, h = b[i].y2 - b[i].y1;
        int c1 = x1 / 4, c2 = (x2 - 1) / 4;                     /* the first and last texel column it touches */
        if (c1 == c2) {                                         /* all in one texel */
            int m = ((1 << ((x2 - 1) % 4 + 1)) - 1) & ~((1 << x1 % 4) - 1);
            pixman_region32_union_rect(&pk[m], &pk[m], c1, b[i].y1, 1, h);
            continue;
        }
        int ia = c1, ib = c2 + 1;                               /* the whole texels */
        if (x1 % 4) {
            pixman_region32_union_rect(&pk[15 & ~((1 << x1 % 4) - 1)], &pk[15 & ~((1 << x1 % 4) - 1)], c1, b[i].y1, 1, h);
            ia++;
        }
        if (x2 % 4) {
            int m = (1 << x2 % 4) - 1;
            pixman_region32_union_rect(&pk[m], &pk[m], c2, b[i].y1, 1, h);
            ib--;
        }
        if (ia < ib) pixman_region32_union_rect(&pk[15], &pk[15], ia, b[i].y1, ib - ia, h);
    }
    bool banding = banded && t > 0 && acc;
    struct pack_view *vs = pack_view_get(be, src);
    struct pack_view *vd = vs ? pack_view_get(be, dst) : NULL;
    struct pack_view *va = vd && banding ? pack_view_get(be, acc) : NULL;
    if (!vd || (banding && !va)) {
        for (int m = 0; m < 16; m++) pixman_region32_fini(&pk[m]);
        return false;
    }
    struct wlr_texture *ts = wlr_texture_from_buffer(be->r, &vs->base);
    struct wlr_texture *ta = ts && banding ? wlr_texture_from_buffer(be->r, &va->base) : NULL;
    struct wlr_render_pass *pass = ts && (ta || !banding) ? wlr_renderer_begin_buffer_pass(be->r, &vd->base, NULL) : NULL;
    if (!pass) {
        if (ts) wlr_texture_destroy(ts);
        if (ta) wlr_texture_destroy(ta);
        for (int m = 0; m < 16; m++) pixman_region32_fini(&pk[m]);
        be->pack_failed = true;
        wlr_log(WLR_ERROR, "glassine-epd: the pack pass cannot import its views: the plain pass");
        return false;
    }
    wlr_gles2_renderer_glassine_lut_pass(be->r, true);
    wlr_gles2_renderer_glassine_pack_pass(be->r, true);
    if (ta) wlr_gles2_renderer_glassine_band_pass(be->r, ta, t);
    for (int m = 15; m > 0; m--) {
        if (pixman_region32_empty(&pk[m])) continue;
        wlr_gles2_renderer_glassine_pack_mask(be->r, m);
        wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){
            .texture = ts, .clip = &pk[m], .blend_mode = WLR_RENDER_BLEND_MODE_NONE, .filter_mode = WLR_SCALE_FILTER_NEAREST });
    }
    wlr_gles2_renderer_glassine_band_pass(be->r, NULL, 0);
    wlr_gles2_renderer_glassine_pack_pass(be->r, false);
    wlr_gles2_renderer_glassine_lut_pass(be->r, false);
    *ok = wlr_render_pass_submit(pass);
    for (int m = 0; m < 16; m++) pixman_region32_fini(&pk[m]);
    if (ta) wlr_texture_destroy(ta);
    wlr_texture_destroy(ts);
    return true;
}


/* the plain pass */
static bool pass_plain(struct epd_pass *be, struct wlr_buffer *src, struct wlr_buffer *dst, struct wlr_buffer *acc, int t,
                       const pixman_region32_t *reg)
{
    bool ok = false;
    struct wlr_texture *tx = wlr_texture_from_buffer(be->r, src);
    struct wlr_texture *at = tx && acc ? wlr_texture_from_buffer(be->r, acc) : NULL;
    struct wlr_render_pass *pass = tx ? wlr_renderer_begin_buffer_pass(be->r, dst, NULL) : NULL;
    if (pass) {
        wlr_gles2_renderer_glassine_lut_pass(be->r, true);
        if (at) wlr_gles2_renderer_glassine_band_pass(be->r, at, t);
        wlr_render_pass_add_texture(pass, &(struct wlr_render_texture_options){
            .texture = tx, .clip = reg, .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
            .filter_mode = WLR_SCALE_FILTER_NEAREST });
        wlr_gles2_renderer_glassine_band_pass(be->r, NULL, 0);
        wlr_gles2_renderer_glassine_lut_pass(be->r, false);
        ok = wlr_render_pass_submit(pass);
    }
    if (at) wlr_texture_destroy(at);
    if (tx) wlr_texture_destroy(tx);
    return ok;
}

void epd_pass_init(struct epd_pass *p, struct wlr_renderer *r, bool pack)
{
    *p = (struct epd_pass){ .r = r, .pack_on = pack };
    wl_list_init(&p->views);
}

void epd_pass_finish(struct epd_pass *p)
{
    struct pack_view *v, *vt;
    wl_list_for_each_safe(v, vt, &p->views, link) wlr_buffer_drop(&v->base);
}

bool epd_pass_run(struct epd_pass *p, struct wlr_buffer *src, struct wlr_buffer *dst, struct wlr_buffer *acc, int t, bool banded,
                  const pixman_region32_t *reg)
{
    bool ok = false;
    struct wlr_buffer *accb = banded && t > 0 ? acc : NULL;     /* (none yet: this one draws plain) */
    if (pass_pack(p, src, dst, accb, t, banded, reg, &ok)) { p->n_packed++; return ok; }
    p->n_plain++;
    return pass_plain(p, src, dst, accb, t, reg);
}

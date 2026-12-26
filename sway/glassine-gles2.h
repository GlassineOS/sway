/* wlroots' GLES renderer, or stand-ins where wlroots is built without it (renderers=[]):
 * a machine without a GPU draws with pixman, and the grey output never starts there. */
#ifndef GLASSINE_GLES2_H
#define GLASSINE_GLES2_H
#include <wlr/config.h>
#if WLR_HAS_GLES2_RENDERER
#include <wlr/render/gles2.h>
#else
#include <stdbool.h>
#include <stdint.h>
struct wlr_renderer;
static inline bool wlr_renderer_is_gles2(struct wlr_renderer *r) { (void)r; return false; }
static inline bool wlr_gles2_renderer_glassine_set_lut(struct wlr_renderer *r, const uint8_t lut[256]) { (void)r; (void)lut; return false; }
static inline void wlr_gles2_renderer_glassine_lut_pass(struct wlr_renderer *r, bool on) { (void)r; (void)on; }
static inline void wlr_gles2_renderer_glassine_pack_pass(struct wlr_renderer *r, bool on) { (void)r; (void)on; }
static inline void wlr_gles2_renderer_glassine_pack_mask(struct wlr_renderer *r, int mask) { (void)r; (void)mask; }
static inline void wlr_gles2_renderer_glassine_fold(struct wlr_renderer *r, bool on) { (void)r; (void)on; }
#endif
#endif

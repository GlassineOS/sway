/* glassine-epd-pass.h: the grey output's table pass, see glassine-epd-pass.c and the backend */
#ifndef GLASSINE_EPD_PASS_H
#define GLASSINE_EPD_PASS_H
#include <stdbool.h>
#include <pixman.h>
#include <wayland-server-core.h>

struct wlr_buffer;
struct wlr_renderer;

struct epd_pass {
    struct wlr_renderer *r;             /* GLES */
    bool pack_on, pack_failed;
    unsigned n_packed, n_plain;         /* passes run each way (tests) */
    struct wl_list views;               /* the 4-pixel views of R8 buffers */
};

void epd_pass_init(struct epd_pass *p, struct wlr_renderer *r, bool pack);
void epd_pass_finish(struct epd_pass *p);
/* src through the table into dst over reg. Packed when possible (see the .c), else plain.
 * false: the pass failed */
bool epd_pass_run(struct epd_pass *p, struct wlr_buffer *src, struct wlr_buffer *dst, const pixman_region32_t *reg);

#endif

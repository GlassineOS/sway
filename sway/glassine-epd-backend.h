/* glassine-epd-backend.h — the Glassine e-ink panel as a wlroots output (see
 * glassine-epd-backend.c, glassine-epd-output-proto.h). Built into the patched sway. */
#ifndef GLASSINE_EPD_BACKEND_H
#define GLASSINE_EPD_BACKEND_H
#include <stdbool.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wlr/backend.h>

/* one output, EPD-1: the portrait panel (GLASSINE_EPD_SIZE=WxH overrides
 * 1404x1872; GLASSINE_EPD_MM=WxH its size in mm, for the density); frames go to glassine-epdd-desktop over GLASSINE_EPD_SOCK */
struct wlr_backend *glassine_epd_backend_create(struct wl_event_loop *loop);
bool glassine_epd_backend_is(struct wlr_backend *backend);
/* for wlr_multi_for_each_backend(.., glassine_epd_backend_renderer, renderer),
 * after the renderer exists and before the backend starts: decides the grey
 * output (GLASSINE_EPD_GREY=1, a GLES renderer with R8 LINEAR render targets) */
void glassine_epd_backend_renderer(struct wlr_backend *backend, void *renderer);
/* the same for the renderer sway re-created after a GPU reset, called before the old renderer and
 * allocator are destroyed: the backend moves its table state and swapchain over */
void glassine_epd_backend_renderer_lost(struct wlr_backend *backend, void *renderer);
/* what the apps said the output's next frame is (the ink protocol's set_content, kind =
 * GLASSINE_EPD_HINT_*; 0, or box NULL: nothing), box in the frame buffer's coordinates.
 * Set right before the output's commit, cleared after it: it goes out with that commit's
 * FRAME if its damage reaches into box. */
struct wlr_box;
void glassine_epd_output_hint(struct wlr_output *output, uint32_t kind, const struct wlr_box *box);
/* the table changed under the fold (glassine-epd-backend.c): true once, then sway must redraw
 * the whole output (wlr_scene_output_damage_whole) before it builds the next frame */
struct wlr_output;
bool glassine_epd_output_take_redraw(struct wlr_output *output);
/* the output is grey: sway renders R8 with *transform */
struct wlr_output;
bool glassine_epd_output_grey(struct wlr_output *output, enum wl_output_transform *transform);

#endif

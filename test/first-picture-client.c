/* A window for first-picture-test.sh: draws one colour at the size it is told, else at its own
 * guess, and says what it was told and drew.
 * first-picture-client APP_ID TITLE [fixed] [slow MS]: fixed = one size only (a dialog);
 * slow = that long for its first picture. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct wp_fractional_scale_manager_v1 *fsm;
static struct wp_viewporter *vpr;
static struct wl_surface *s;
static struct wp_viewport *vp;
static int w, h, scale, drawn_w, drawn_h, drawn_scale, fixed, slow, quit;

static void draw(void)
{
	int lw = w > 0 ? w : 300, lh = h > 0 ? h : 300, f = scale ? scale : 120;
	if (lw == drawn_w && lh == drawn_h && f == drawn_scale) { wl_surface_commit(s); return; }
	if (slow && !drawn_w) usleep(slow * 1000);
	int pw = (lw * f + 60) / 120, ph = (lh * f + 60) / 120, size = pw * ph * 4;
	int fd = memfd_create("b", 0);
	if (ftruncate(fd, size)) exit(1);
	unsigned *px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (int i = 0; i < pw * ph; i++) px[i] = 0xff808080;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	struct wl_buffer *b = wl_shm_pool_create_buffer(pool, 0, pw, ph, pw * 4, WL_SHM_FORMAT_XRGB8888);
	munmap(px, size); close(fd);
	wp_viewport_set_destination(vp, lw, lh);
	wl_surface_attach(s, b, 0, 0);
	wl_surface_damage_buffer(s, 0, 0, pw, ph);
	wl_surface_commit(s);
	drawn_w = lw; drawn_h = lh; drawn_scale = f;
	printf("drew %dx%d at %d\n", lw, lh, f);
}
static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) { xdg_surface_ack_configure(xs, serial); draw(); }
static const struct xdg_surface_listener xs_lis = { xs_configure };
static void top_configure(void *d, struct xdg_toplevel *t, int32_t nw, int32_t nh, struct wl_array *st)
{
	int active = 0, tiled = 0;
	uint32_t *e;
	wl_array_for_each(e, st) { active |= *e == XDG_TOPLEVEL_STATE_ACTIVATED; tiled |= *e == XDG_TOPLEVEL_STATE_TILED_LEFT; }
	if (!fixed && nw > 0) { w = nw; h = nh; }
	printf("told %dx%d%s%s\n", nw, nh, tiled ? " tiled" : "", active ? " active" : "");
}
static void top_close(void *d, struct xdg_toplevel *t) { printf("closed\n"); quit = 1; }
static void top_bounds(void *d, struct xdg_toplevel *t, int32_t bw, int32_t bh) {}
static void top_caps(void *d, struct xdg_toplevel *t, struct wl_array *a) {}
static const struct xdg_toplevel_listener top_lis = { top_configure, top_close, top_bounds, top_caps };
static void ping(void *d, struct xdg_wm_base *b, uint32_t serial) { xdg_wm_base_pong(b, serial); }
static const struct xdg_wm_base_listener wm_lis = { ping };
static void preferred(void *d, struct wp_fractional_scale_v1 *f, uint32_t v)
{
	if (scale == (int)v) return;
	scale = v;
	if (drawn_w) draw();
}
static const struct wp_fractional_scale_v1_listener fs_lis = { preferred };
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	if (!strcmp(i, wl_compositor_interface.name)) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4);
	else if (!strcmp(i, wl_shm_interface.name)) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
	else if (!strcmp(i, xdg_wm_base_interface.name)) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 2);
	else if (!strcmp(i, wp_viewporter_interface.name)) vpr = wl_registry_bind(r, n, &wp_viewporter_interface, 1);
	else if (!strcmp(i, wp_fractional_scale_manager_v1_interface.name)) fsm = wl_registry_bind(r, n, &wp_fractional_scale_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static const struct wl_registry_listener reg_lis = { global, gone };

int main(int argc, char **argv)
{
	if (argc < 3) return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 3; i < argc; i++) {
		if (!strcmp(argv[i], "fixed")) fixed = 1;
		else if (!strcmp(argv[i], "slow") && i + 1 < argc) slow = atoi(argv[++i]);
	}
	struct wl_display *dpy = wl_display_connect(NULL);
	if (!dpy) return 1;
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_lis, NULL);
	wl_display_roundtrip(dpy);
	xdg_wm_base_add_listener(wm, &wm_lis, NULL);
	s = wl_compositor_create_surface(comp);
	vp = wp_viewporter_get_viewport(vpr, s);
	wp_fractional_scale_v1_add_listener(wp_fractional_scale_manager_v1_get_fractional_scale(fsm, s), &fs_lis, NULL);
	struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(xs, &xs_lis, NULL);
	struct xdg_toplevel *t = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(t, &top_lis, NULL);
	xdg_toplevel_set_app_id(t, argv[1]);
	xdg_toplevel_set_title(t, argv[2]);
	if (fixed) { w = 200; h = 100; xdg_toplevel_set_min_size(t, w, h); xdg_toplevel_set_max_size(t, w, h); }
	wl_surface_commit(s);
	while (!quit && wl_display_dispatch(dpy) >= 0) {}
	return 0;
}

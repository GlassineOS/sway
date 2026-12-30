/* epd-output-client: the Wayland client of epd-output-test.sh. A fullscreen xdg toplevel
 * (app_id epd-output) with one buffer of BW x BH pixels, all mid grey, shown at the size the
 * compositor configures (wp_viewporter), as an app's buffer at a fractional scale is.
 * It takes fractional scales (wp_fractional_scale_v1), so it is configured in layout pixels.
 * epd-output-client BW BH [HOW]: stays until killed. HOW is what the buffer's file is:
 *   sealable (default)  a memfd that allows sealing, unsealed
 *   sealed              ... that the client sealed itself, for good
 *   unsealable          a memfd made without MFD_ALLOW_SEALING
 *   xbgr                sealable, but the pixels in XBGR8888
 * Its rows are 64 bytes longer than the pixels, so the sink's BUF line tells the window's
 * own buffer (scanned out) from one of sway's. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct wp_viewporter *vpr;
static struct wp_fractional_scale_manager_v1 *fsm;
static struct wl_surface *s;
static struct wp_viewport *vp;
static struct wl_buffer *buf;
static int bw, bh, cw, ch, sw, sh;

/* the whole buffer, at the size last configured */
static void draw(void)
{
	if (cw > 0 && ch > 0)
		wp_viewport_set_destination(vp, sw = cw, sh = ch);
	wl_surface_attach(s, buf, 0, 0);
	wl_surface_damage_buffer(s, 0, 0, bw, bh);
	wl_surface_commit(s);
	printf("shown %dx%d as %dx%d\n", bw, bh, sw, sh);
}

static void wm_ping(void *d, struct xdg_wm_base *w, uint32_t serial) { xdg_wm_base_pong(w, serial); }
static const struct xdg_wm_base_listener wm_l = { .ping = wm_ping };
static void xs_configure(void *d, struct xdg_surface *x, uint32_t serial)
{
	xdg_surface_ack_configure(x, serial);
	draw();
}
static const struct xdg_surface_listener xs_l = { .configure = xs_configure };
static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *st) { cw = w, ch = h; }
static void top_close(void *d, struct xdg_toplevel *t) {}
static const struct xdg_toplevel_listener top_l = { .configure = top_configure, .close = top_close };

static void reg_global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver)
{
	if (!strcmp(iface, wl_compositor_interface.name))
		comp = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	else if (!strcmp(iface, wl_shm_interface.name))
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(iface, xdg_wm_base_interface.name))
		wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	else if (!strcmp(iface, wp_viewporter_interface.name))
		vpr = wl_registry_bind(r, name, &wp_viewporter_interface, 1);
	else if (!strcmp(iface, wp_fractional_scale_manager_v1_interface.name))
		fsm = wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1);
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name) {}
static void preferred(void *d, struct wp_fractional_scale_v1 *f, uint32_t scale) {}
static const struct wp_fractional_scale_v1_listener fs_l = { .preferred_scale = preferred };
static const struct wl_registry_listener reg_l = { .global = reg_global, .global_remove = reg_remove };

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 3 || argc > 4)
		return 2;
	const char *how = argc > 3 ? argv[3] : "sealable";
	bw = atoi(argv[1]), bh = atoi(argv[2]);
	struct wl_display *dpy = wl_display_connect(NULL);
	if (!dpy)
		return 1;
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL);
	wl_display_roundtrip(dpy);
	if (!comp || !shm || !wm || !vpr || !fsm)
		return 1;
	xdg_wm_base_add_listener(wm, &wm_l, NULL);
	int stride = bw * 4 + 64, size = stride * bh;
	int fd = memfd_create("epd-output", MFD_CLOEXEC | (strcmp(how, "unsealable") ? MFD_ALLOW_SEALING : 0));
	if (fd < 0 || ftruncate(fd, size) < 0)
		return 1;
	if (!strcmp(how, "sealed") && fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_SEAL) < 0)
		return 1;
	uint32_t *px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (int i = 0; i < size / 4; i++)
		px[i] = 0xff808080u;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	buf = wl_shm_pool_create_buffer(pool, 0, bw, bh, stride,
		strcmp(how, "xbgr") ? WL_SHM_FORMAT_XRGB8888 : WL_SHM_FORMAT_XBGR8888);
	s = wl_compositor_create_surface(comp);
	vp = wp_viewporter_get_viewport(vpr, s);
	wp_fractional_scale_v1_add_listener(wp_fractional_scale_manager_v1_get_fractional_scale(fsm, s), &fs_l, NULL);
	struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(xs, &xs_l, NULL);
	struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(top, &top_l, NULL);
	xdg_toplevel_set_app_id(top, "epd-output");
	xdg_toplevel_set_fullscreen(top, NULL);
	wl_surface_commit(s);
	while (wl_display_dispatch(dpy) >= 0)
		;
	return 0;
}

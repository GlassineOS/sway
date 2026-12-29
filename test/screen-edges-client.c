/* Prints the first output's size in pixels and the colours of its last column and last row, "mixed" for more than one. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "wlr-screencopy-client-protocol.h"

static struct wl_shm *shm;
static struct wl_output *out;
static struct zwlr_screencopy_manager_v1 *man;
static uint32_t *px;
static struct wl_buffer *buf;
static uint32_t W, H, S, flip;
static int done;

static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
	(void)d; (void)v;
	if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
	else if (!strcmp(i, "wl_output") && !out) out = wl_registry_bind(r, n, &wl_output_interface, 1);
	else if (!strcmp(i, "zwlr_screencopy_manager_v1")) man = wl_registry_bind(r, n, &zwlr_screencopy_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener reg = { global, gone };

static void f_buffer(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h, uint32_t stride)
{
	(void)d;
	W = w; H = h; S = stride;
	int fd = memfd_create("edges", 0);
	if (fd < 0 || ftruncate(fd, (off_t)stride * h)) return;
	px = mmap(NULL, (size_t)stride * h, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	struct wl_shm_pool *p = wl_shm_create_pool(shm, fd, stride * h);
	buf = wl_shm_pool_create_buffer(p, 0, w, h, stride, fmt);
	zwlr_screencopy_frame_v1_copy(f, buf);
}
static void f_flags(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fl) { (void)d; (void)f; flip = fl & 1; }
static void f_ready(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) { (void)d; (void)f; (void)a; (void)b; (void)c; done = 1; }
static void f_failed(void *d, struct zwlr_screencopy_frame_v1 *f) { (void)d; (void)f; done = -1; }
static const struct zwlr_screencopy_frame_v1_listener fl = { .buffer = f_buffer, .flags = f_flags, .ready = f_ready, .failed = f_failed };

static void line(const char *what, uint32_t x, uint32_t y, uint32_t dx, uint32_t dy, uint32_t n)
{
	uint32_t c = px[y * S / 4 + x] & 0xffffff, same = 1;
	for (uint32_t i = 0; i < n; i++) same &= (px[(y + i * dy) * S / 4 + x + i * dx] & 0xffffff) == c;
	if (same) printf(" %s %06x", what, c);
	else printf(" %s mixed", what);
}

int main(void)
{
	struct wl_display *dpy = wl_display_connect(NULL);
	if (!dpy) return 1;
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg, NULL);
	wl_display_roundtrip(dpy);
	if (!shm || !out || !man) return 1;
	struct zwlr_screencopy_frame_v1 *f = zwlr_screencopy_manager_v1_capture_output(man, 0, out);
	zwlr_screencopy_frame_v1_add_listener(f, &fl, NULL);
	while (!done && wl_display_dispatch(dpy) >= 0) ;
	if (done != 1 || !px) return 1;
	printf("%ux%u", W, H);
	line("right", W - 1, 0, 0, 1, H);
	line("bottom", 0, flip ? 0 : H - 1, 1, 0, W);
	printf("\n");
	return 0;
}

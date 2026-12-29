/* Glassine: see glassine-first-picture.h */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_xdg_shell.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/criteria.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "glassine-first-picture.h"
#include "glassine-view-px.h"
#include "log.h"
#include "util.h"

#define STANDIN_ID "glassine-placeholder"
#define NEXT_MS 10000

static bool is_standin(struct sway_view *view)
{
	const char *id = view_get_app_id(view);
	return id && !strcmp(id, STANDIN_ID);
}

/* pid is `of`, or started by it (over any number of processes) */
static bool descends(pid_t pid, pid_t of)
{
	for (int hops = 0; pid > 0 && hops < 32; hops++) {
		if (pid == of) return true;
		char path[64], line[512];
		snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
		FILE *f = fopen(path, "r");
		if (!f) return false;
		char *end = fgets(line, sizeof line, f) ? strrchr(line, ')') : NULL;
		fclose(f);
		int parent = 0;
		if (!end || sscanf(end + 1, " %*c %d", &parent) != 1) return false;
		pid = parent;
	}
	return false;
}

struct look { struct sway_view *view; const char *id; pid_t pid; struct sway_container *by_id; };

static bool standin_for(struct sway_container *con, void *data)
{
	struct look *l = data;
	if (!con->view || con->node.destroying || !con->pending.workspace || !is_standin(con->view)) return false;
	const char *title = view_get_title(con->view);
	int pid = 0, at = 0;
	if (!title || sscanf(title, "glassine-ph %d %n", &pid, &at) < 1 || at <= 0) return false;
	if (pid > 0 && l->pid > 0 && descends(l->pid, pid)) return true;
	/* the ids: whole words, in any case */
	size_t n = l->id ? strlen(l->id) : 0;
	for (const char *p = title + at; n && *p; ) {
		size_t w = strcspn(p, " ");
		if (w == n && !strncasecmp(p, l->id, n)) { l->by_id = con; break; }
		p += w;
		p += strspn(p, " ");
	}
	return false;
}

struct sway_container *glassine_standin(struct sway_view *view)
{
	if (view->type != SWAY_VIEW_XDG_SHELL || is_standin(view)) return NULL;
	struct look l = { .view = view, .id = view_get_app_id(view) };
	wl_client_get_credentials(wl_resource_get_client(view->wlr_xdg_toplevel->base->surface->resource), &l.pid, NULL, NULL);
	struct sway_container *con = root_find_container(standin_for, &l);
	return con ? con : l.by_id;
}

/* a window that will not be a tile: a dialog, one size only, or a rule of the config */
static bool floats(struct sway_view *view)
{
	if (view->impl->wants_floating && view->impl->wants_floating(view)) return true;
	/* (a rule is matched against a window with a container: an empty one until it has its own) */
	struct sway_container none = { .view = view, .marks = view->container ? NULL : create_list() };
	if (!view->container) view->container = &none;
	list_t *rules = criteria_for_view(view, CT_COMMAND);
	if (view->container == &none) view->container = NULL;
	list_free(none.marks);
	bool floats = false;
	for (int i = 0; i < rules->length && !floats; i++) {
		struct criteria *c = rules->items[i];
		floats = strstr(c->cmdlist, "floating enable") || strstr(c->cmdlist, "floating toggle") ||
			strstr(c->cmdlist, "scratchpad") || strstr(c->cmdlist, "fullscreen");
	}
	list_free(rules);
	return floats;
}

static char *next_ws;
static struct timespec next_at;

static bool next_is(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return next_ws && (now.tv_sec - next_at.tv_sec) * 1000 + (now.tv_nsec - next_at.tv_nsec) / 1000000 < NEXT_MS;
}

/* glassine_next NAME: the next tiled window opens on this workspace, which is then shown.
 * glassine_next -: none waits any more */
struct cmd_results *cmd_glassine_next(int argc, char **argv)
{
	struct cmd_results *error = checkarg(argc, "glassine_next", EXPECTED_EQUAL_TO, 1);
	if (error) return error;
	free(next_ws);
	next_ws = NULL;
	if (strcmp(argv[0], "-")) {
		next_ws = strdup(argv[0]);
		if (!next_ws) return cmd_results_new(CMD_FAILURE, "no memory");
		clock_gettime(CLOCK_MONOTONIC, &next_at);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct sway_workspace *glassine_next_take(struct sway_view *view)
{
	if (!next_is() || floats(view)) return NULL;
	struct sway_workspace *ws = workspace_by_name(next_ws);
	if (!ws) ws = workspace_create(NULL, next_ws);
	free(next_ws);
	next_ws = NULL;
	return ws;
}

/* where a new window goes and the output it is on; ws NULL: a workspace that is not there yet */
static struct sway_output *place(struct sway_workspace **ws)
{
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *here = seat_get_focused_workspace(seat);
	if (!here) here = seat_get_last_known_workspace(seat);
	*ws = here;
	if (next_is()) {
		*ws = workspace_by_name(next_ws);
		if (*ws) here = *ws;
	}
	return here ? here->output : NULL;
}

/* the box of a lone tile */
static void lone_tile(struct sway_output *output, struct sway_workspace *ws, double *w, double *h)
{
	/* a workspace of the output that is laid out has its gaps taken off already */
	for (int i = 0; (!ws || ws->width <= 0) && i < output->workspaces->length; i++) {
		ws = output->workspaces->items[i];
	}
	*w = ws && ws->width > 0 ? ws->width : output->usable_area.width;
	*h = ws && ws->height > 0 ? ws->height : output->usable_area.height;
}

void glassine_first_configure(struct sway_view *view)
{
	struct wlr_xdg_toplevel *top = view->wlr_xdg_toplevel;
	struct wlr_surface *surface = top->base->surface;
	view->first_width = view->first_height = 0;
	struct sway_container *standin = glassine_standin(view);
	struct sway_workspace *ws = NULL;
	struct sway_output *output = standin ? standin->pending.workspace->output : place(&ws);
	if (!output || !output->wlr_output) return;
	float scale = output->wlr_output->scale;
	wlr_fractional_scale_v1_notify_scale(surface, scale);
	wlr_surface_set_preferred_buffer_scale(surface, wlr_fractional_scale_v1_whole_scale(surface, scale));
	if (top->requested.fullscreen || floats(view)) return;
	double w = 0, h = 0;
	if (standin) {
		w = standin->pending.content_width;
		h = standin->pending.content_height;
	} else if (!ws || !ws->tiling->length) {
		int b = config->border == B_PIXEL ? 2 * config->border_thickness : 0;
		if (config->border == B_NORMAL) return;     /* (a title bar: as before) */
		lone_tile(output, ws, &w, &h);
		w -= b;
		h -= b;
	}
	sway_log(SWAY_DEBUG, "glassine: %s: first commit, placeholder %zu, %gx%g", top->app_id ? top->app_id : "(no id)",
		standin ? standin->node.id : 0, w, h);
	if (w < 1 || h < 1) return;                     /* beside others: glassine-swayd's layout decides */
	view->first_width = w;
	view->first_height = h;
	int uw = w, uh = h, n = glassine_px_whole(scale);
	if (!wlr_fractional_scale_v1_surface_has_object(surface) && lroundf(scale * 120) != n * 120) {
		/* shown pixel for pixel: its size in units of n output pixels (glassine-view-px.h) */
		uw = ((int)round(uw * scale) + n - 1) / n;
		uh = ((int)round(uh * scale) + n - 1) / n;
	}
	wlr_xdg_toplevel_set_tiled(top, WLR_EDGE_LEFT | WLR_EDGE_RIGHT | WLR_EDGE_TOP | WLR_EDGE_BOTTOM);
	wlr_xdg_toplevel_set_activated(top, true);
	wlr_xdg_toplevel_set_size(top, uw, uh);
	sway_log(SWAY_DEBUG, "glassine: %s is told %dx%d at %.4f before it draws%s", top->app_id ? top->app_id : "(no id)",
		uw, uh, scale, standin ? " (its placeholder's place)" : "");
}

bool glassine_first_told(const struct sway_view *view, double width, double height)
{
	return view->first_width > 0 && view->px_n == 0 && (int)view->first_width == (int)width &&
		(int)view->first_height == (int)height;
}

void glassine_take_place(struct sway_container *standin, struct sway_view *view)
{
	size_t id = standin->node.id;
	container_replace(standin, view->container);
	char mark[48];
	snprintf(mark, sizeof mark, "_glassine_for_%zu", id);
	container_add_mark(view->container, mark);
	wlr_scene_node_set_enabled(&standin->scene_tree->node, false);
	view_close(standin->view);
	sway_log(SWAY_DEBUG, "glassine: view %zu takes the place of placeholder %zu", view->container->node.id, id);
}

/* ---- a plain background ---------------------------------------------------- */
/* A size in layout units is whole, so at a fractional scale it can end up to a unit before the
 * panel does (1072x1448 at 2.1083: 508x686 units, 1071x1446 pixels), and nothing draws the rest:
 * it stays black, or keeps what was there. One unit more where that is so and no other output
 * begins there. */
static void to_the_edge(struct sway_output *output, int *width, int *height)
{
	int pw, ph;
	double scale = output->wlr_output->scale;
	wlr_output_transformed_resolution(output->wlr_output, &pw, &ph);
	bool right = lround(*width * scale) < pw, below = lround(*height * scale) < ph;
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *o = root->outputs->items[i];
		if (o == output) continue;
		if (o->lx >= output->lx + output->width) right = false;
		if (o->ly >= output->ly + output->height) below = false;
	}
	*width += right;
	*height += below;
}

void glassine_fullscreen_background(struct sway_output *output, int width, int height)
{
	struct wlr_scene_rect *bg = output->glassine_bg;
	const float black[4] = { 0.f, 0.f, 0.f, 1.f };
	to_the_edge(output, &width, &height);
	wlr_scene_rect_set_color(output->fullscreen_background, bg && bg->node.enabled ? bg->color : black);
	wlr_scene_rect_set_size(output->fullscreen_background, width, height);
}

void glassine_background(struct sway_output *output)
{
	const char *color = NULL;
	char id[256];
	output_get_identifier(id, sizeof id, output);
	for (int all = 1; all >= 0; all--) {            /* "*" first: the output's own words win */
		for (int i = 0; i < config->output_configs->length; i++) {
			struct output_config *oc = config->output_configs->items[i];
			bool star = !strcmp(oc->name, "*");
			if (!oc->background || star != all) continue;
			if (!star && strcmp(oc->name, output->wlr_output->name) && strcmp(oc->name, id)) continue;
			color = oc->background_option && !strcmp(oc->background_option, "solid_color") ? oc->background : NULL;
		}
	}
	uint32_t c;
	if (!config->swaybg_command || !color || !parse_color(color, &c)) {
		if (output->glassine_bg) wlr_scene_node_set_enabled(&output->glassine_bg->node, false);
		return;
	}
	float rgba[4];
	color_to_rgba(rgba, c);
	if (!output->glassine_bg) {
		output->glassine_bg = wlr_scene_rect_create(output->layers.shell_background, 0, 0, rgba);
		if (!output->glassine_bg) return;
		wlr_scene_node_lower_to_bottom(&output->glassine_bg->node);
	}
	wlr_scene_node_set_enabled(&output->glassine_bg->node, true);
	wlr_scene_rect_set_color(output->glassine_bg, rgba);
	int width = output->width, height = output->height;
	to_the_edge(output, &width, &height);
	wlr_scene_rect_set_size(output->glassine_bg, width, height);
}

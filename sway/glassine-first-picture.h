/* Glassine: an app opens in one repaint (GlassineOS/shell specs/030-first-picture).
 *
 * A tiled window is told its size and scale before it draws at all, and an app's window takes the
 * place of its launch placeholder in one transaction. The placeholder is glassine-shell's: app id
 * "glassine-placeholder", title "glassine-ph PID ID...": the started process and the ids the app's
 * window may have. The window that took a place carries the mark "_glassine_for_N", N the
 * placeholder's id, for glassine-swayd's order of windows. */
#ifndef GLASSINE_FIRST_PICTURE_H
#define GLASSINE_FIRST_PICTURE_H
#include <stdbool.h>
struct sway_view;
struct sway_workspace;
struct sway_output;

/* at the surface's first commit, before anything is drawn */
void glassine_first_configure(struct sway_view *view);
/* the placeholder that holds a place for this view, or NULL */
struct sway_container *glassine_standin(struct sway_view *view);
/* view's container takes the placeholder's place; the placeholder is hidden and asked to close */
void glassine_take_place(struct sway_container *standin, struct sway_view *view);
/* the workspace `glassine_next` named for the next tiled window (made if need be), used once; or NULL */
struct sway_workspace *glassine_next_take(struct sway_view *view);
/* the view was told this size before it drew: the map needs no other configure */
bool glassine_first_told(const struct sway_view *view, double width, double height);
/* an output's plain background colour, drawn by sway itself */
void glassine_background(struct sway_output *output);
/* what lies behind a full-screen window: that colour (black without one), to the panel's last pixel */
void glassine_fullscreen_background(struct sway_output *output, int width, int height);
#endif

# GlassineOS sway

Sway 1.12 with the patches GlassineOS needs for its e-ink panel, as commits on
branch `glassine/1.12` on top of upstream's tag (the earlier line, sway 1.10.1 / wlroots 0.18.2,
stays on `glassine/1.10.1`). Releases are tagged
`<ver>-glassine<N>`. Upstream's `README.md` still describes sway itself.

Our additions are MIT, like sway (`LICENSE`), except `protocols/glassine-ink-v1.xml` and
`protocols/glassine-handwriting-v1.xml`, which are GPL-2.0-or-later like their main copies in
[GlassineOS/protocols](https://github.com/GlassineOS/protocols).

| Path | What |
|---|---|
| `sway/glassine-epd-backend.c`, `sway/glassine-epd-output-proto.h` | the output backend that hands frames to the panel daemon ([GlassineOS/epd](https://github.com/GlassineOS/epd)). The panel: 1404x1872 and 157x209 mm unless `GLASSINE_EPD_SIZE=WxH` (the mode, as the desktop sees it) and `GLASSINE_EPD_MM=WxH` say another; only buffers of the whole mode are handed on, and an app's own shm buffer only if the daemon takes it (XRGB/ARGB8888 in a memfd that can be sealed against shrinking), else it is composited |
| `sway/glassine-gesture.*`, `sway/glassine-popup-hint.*` | touch gestures (3/4-finger swipes, two-finger tap, edge swipes), popup hints |
| `sway/glassine-gesture-action.*` | the gestures file's action ids (old ones read and mapped; `show-bar` for the bar over an immersive window), defaults, the edge lines, the exit guard, and the request each action sends |
| `sway/glassine-ink-area.c`, `protocols/glassine-ink-v1.xml` | the pen's ink areas: on windows, input-method popups (the keyboard's handwriting paper) and layer surfaces, each owner with a key that lasts its lifetime; the panel daemon inks a stroke only if it starts in an area, and then only on that owner's part of the panel, past a writing region's edge over the visible window (GlassineOS/epd `epd-inkarea.h`). Version 4: what an app says a commit is (`set_content`: a new page, or a step of a movement it drives) goes out with the panel output's frame that shows it (`glassine-epd-backend.c`). Version 5 adds two kinds, flash (a page with the full refresh) and ui (the app's controls, no page); where commits meet in one frame: flash > page > motion > ui |
| `sway/glassine-handwriting.*`, `sway/glassine-handwriting-sway.*`, `protocols/glassine-handwriting-v1.xml` | the pen interface of handwriting (GlassineOS/handwriting spec 004): an app's pen strokes as numbered vector strokes, with the handwriting service (started from here, its channel on fd 3) their neatened versions, readings and candidates; `glassine-handwriting.c` uses libwayland-server and json-c only, `-sway.c` feeds it the tablet tool and the security context's app id. `GLASSINE_HANDWRITING_SERVICE` names the service (empty: none). Version 2: writing regions (spec 005), each stroke routed to the topmost region it starts in, in region coordinates; every region in ink mode is also an ink area of its surface (`glassine-ink-area.c` asks `glassine_hw_regions`), so the pen's raw ink shows there without the app registering areas; the channel's region ops are in `docs/handwriting-channel.md` |
| `sway/glassine-first-picture.*` | an app opens in one repaint (GlassineOS/shell spec 030): a tiled window is told its size and scale before it draws; an app's window takes its launch placeholder's place in one transaction (mark `_glassine_for_N`); `glassine_next WORKSPACE`: where the next tiled window opens, once, within 10 s (`-`: withdrawn); a plain output background is drawn by sway, swaybg is only for pictures |
| `sway/glassine-output-density.*` | the person's px per mm of an output of unknown size, from `~/.config/glassine/output-density` (written by Settings), for the pen interface's units (handwriting spec 004 FR-017); and which reported physical sizes count (GlassineOS/shell spec 012 FR-006): an output whose reported size is implausible is of unknown size |
| `sway/glassine-view-px.*`, `wlroots/0010-pixel-trees.patch` | fractional output scales without resampling, see "Fractional output scales" below |
| `glassine_background`, `glassine_fullscreen_background`, `wlroots/0013-last-pixels.patch` | the background (and what lies behind a full-screen window, in the background's colour) reaches the panel's last row and column at a fractional scale, where the layout's whole units end before them; test: `test/first-picture-test.sh` |
| `wlroots/` | our wlroots 0.20.2 patches (numbered as in the 0.18.2 line; 0005 is gone, upstream fixed it; 0008, the dead band, is gone: removed on purpose) (0011: the table pass on 4-pixel RGBA8 views of R8 buffers, `GLASSINE_EPD_PACK=0` turns it off; 0012: the fold, the table inside the compositing shaders, `GLASSINE_EPD_FOLD=0` goes back to the separate pass); `setup.sh` puts them in a subproject, linked statically; 0013: the CPU renderer copies a picture that is a pixel or two off instead of scaling it; 0014: it leaves out layers without a visible pixel |
| `sway/glassine-gles2.h` | wlroots' GLES renderer, or stand-ins in a build without it (`NO_GPU=1`: the 32-bit ARM package, for a machine without a GPU: pixman draws, frames stay XRGB, no Mesa) |
| `build-glassine.sh` | arm64 build on Alpine 3.24 |
| `test/` | host tests, see `test/README.md` (`gesture-action-test.sh`, `gesture-edge-test.sh`, `shm-seal-test.sh`, `ink-popup-test.sh`, `content-hint-test.sh`, `handwriting-test.sh`, `handwriting-regions-test.sh`, `output-density-test.sh`, `ui-scale-test.sh` and `epd-output-test.sh` run; the rest not ported yet) |

## Port from sway 1.10.1 / wlroots 0.18.2 to sway 1.12 / wlroots 0.20.2

Upstream 1.12 needs wlroots 0.20 (`>=0.20.0 <0.21.0`), which `wlroots/setup.sh` fetches. What the
port changed (behaviour is meant to be the same):

- wlroots 0005 (xwm owns `wm_fd[0]`, no double close) is dropped: 0.20's `xwayland.c` sets
  `wm_fd[0] = -1` itself after `xwm_create` takes it. 0001, 0002, 0003, 0004, 0007, 0009 and
  0011 apply with offsets, 0001 (the grey flag) and 0003 by hand where `pass.c` moved. 0006
  (heap allocator) and 0010 (pixel trees) are reworked: in 0.20 `scene_entry_render` scales
  and turns a box in one step (`transform_output_box`), so the pixel view's box is made in output
  pixels and only turned (`transform_output_box_only`); damage goes through
  `output_to_buffer_coords`; `scene_node_get_size` is no longer static, so it is the pixel-aware
  one and `scene_node_get_raw_size` the plain one. 0010 also adds
  `wlr_scene_surface_get_clip` (the clip field is private in 0.20).
- sway: `wlr_scene_output_needs_frame` replaces the gamma/damage test in the repaint (gamma
  control is part of the output's color state upstream); the backend sets
  `backend.buffer_caps` (no `get_buffer_caps`), `wlr_swapchain_acquire` has no age argument,
  `wlr_damage_ring_set_bounds` is gone (the ring clips to the buffer), `present.when` is a
  `struct timespec`, `wlr_xdg_surface_get_geometry` is the `geometry` field, and a scene
  buffer's size is `buffer->width/height`. The 4 MiB event buffer limit is set after upstream's
  1 MiB one.
- Not changed by the port: wp-fifo-v1 and wp-commit-timing-v1 are not in wlroots 0.20 (fifo-v1
  is still an open wlroots merge request), so sway 1.12 does not offer them either.

## Fractional output scales

An output's scale F may be fractional (`output NAME scale F`, kept in 120ths). Nothing a
client draws is resampled for it:

- **A client with fractional scale** (it made a `wp_fractional_scale_v1` object for the
  surface) is told F and draws buffers of round(size × F) pixels, as in upstream sway. Where
  such a buffer is a pixel wider or higher than its box in output pixels (the scene rounds
  a box's edges, the client its size), the extra row or column is cut; where it is a pixel
  short, its last row or column is drawn twice. It is never stretched.
- **A client that takes only whole scales** (no such object on its toplevel's surface when
  the window maps) is told the nearest whole number N to F, at least 1, as `wl_output.scale`
  and as the preferred buffer scale (upstream: the next whole number up), and its window is a
  *pixel view*: it is shown pixel for pixel, one buffer pixel on one output pixel. The window
  then has coordinates of its own, *units*: one unit is N output pixels, F/N units make a
  layout px. Everything the client is told or tells is in units: the configure size (the
  box's output pixels over N, rounded up; the cut part of the last unit is not shown), its
  geometry and size hints, its subsurfaces' and popups' positions, the popup's constraint
  box, pointer, touch and tablet positions, pointer constraints, the text field's cursor
  rectangle, ink areas, writing regions and pen strokes. A client that wants a size in
  layout px (design px) draws F/N of its units per layout px; it sees only N, so F has to
  reach it another way (the session's published scale).
- At a whole F a window takes sway's own path, as in upstream sway.

The pen interface's points per mm stay the output's density over its scale; while the pen
writes on a pixel view they are the density over N, as the strokes are in units.

Limits: layer surfaces, input-method popups, lock surfaces and drag icons of whole-scale-only
clients are told N too but are still scaled by the renderer (from N to F); Xwayland windows
are scaled as before (Xwayland is told the nearest whole scale); a window that lies on two
outputs of different scales is pixel for pixel only on the one its workspace is on; an ink
area's edge on a pixel view can be a layout px off; `glassine_ink` command boxes on a pixel
view are in its units, as is the `geometry` of a pixel view in `get_tree`. `wl_output.scale`
is the nearest whole number for every client, so a client with fractional scale that sizes
something by it (a cursor) gets the smaller one below N.5. An output's layout size is its pixels over F cut to whole layout px,
so up to a layout px at its right and bottom edge shows nothing (as in upstream sway).

`get_outputs` carries `glassine_physical_width` and `glassine_physical_height`: the size in
mm the output reports (0: none), unjudged.

**Status:** not what devices run yet. Builds still come from the private development
tree, which also still uses older runtime names. Those names change for both at the
cutover, so this repository doesn't work against a running system today.

Written largely by AI agents and not reviewed by anyone who knows these subsystems well.

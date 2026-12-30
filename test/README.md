# Host tests

`glassine-epd-sink.c` stands in for the panel daemon. `host-test.sh` runs this sway headless
and check what it sends.

**Not ported yet.** These scripts still expect the tree they came from: they apply patches
to a sway tarball and take sources from a neighbouring `src/` directory. They don't run
from this repository until that's changed. `build-glassine.sh` does run.

`pack-pass-test.sh [SHADERDIR] [TRIALS]` runs too, with the host's C compiler, EGL/GLES 3/GBM and a
render node (exit 77: none): it runs the table pass of the grey output plain (a byte a fragment)
and packed (four bytes a fragment on an RGBA8 view of a quarter of the width, wlroots 0011 and the
backend's pack pass) over random tables (random, identity, gamma 1.8),
random sources and damage boxes, with the real shader sources, and compares
the targets byte for byte: the damage's pixels, and the whole target for
the case the backend relies on (right outside the damage; the packed pass redraws whole columns of 4).

`pack-seq-test.sh [TRIALS]` runs too (Docker, a render node): it builds our wlroots and
`sway/glassine-epd-pass.c` (the backend's table pass) and runs the real GLES renderer with the pack
pass on and off through the backend's sequences (frames over a target ring of two, each target also redrawing what it missed, whole-picture frames),
comparing both targets byte for byte after every step.

`fold-test.sh [TRIALS]` runs too (Docker, a render node): it builds our wlroots and runs the real GLES
renderer, twice (luma and luminance), over scenes of layers (a whole-target clear, rects, ARGB and XRGB
textures, opaque and translucent) drawn in steps with partial damage and a table that changes midway:
the grey output's separate table pass (`sway/glassine-epd-pass.c`) against the table folded into the
compositing shaders (wlroots 0012), byte for byte. Opaque pixels must be equal (luminance: or one table
index off, the store's rounding of q, counted apart); blended pixels are counted and their difference
reported (with the identity table at most 1).

`gesture-action-test.sh` does run, with the host's C compiler and nothing else: it checks
`sway/glassine-gesture-action.c`, the gestures file's old and new action ids, the
defaults, and the request each action sends (glassine-swayd's socket faked in a temporary
`XDG_RUNTIME_DIR`). The binary goes to `build-test/`, which git ignores; the fake socket's
directory goes under `$TMPDIR` (`/tmp`), since a deep checkout's path would be over the 108-byte
socket path limit. A `$TMPDIR` that is still too long makes the test exit 77: a skip, not a pass.
It also checks the `edge EDGE ACTION` lines, their defaults (top `show-bar`, the others `nothing`)
the exit guard (no trigger leaves an immersive window: the top edge is `show-bar`), and that a
`show-bar` edge is tracked only over an immersive window.

`gesture-edge-test.sh` runs too, with the host's C compiler: it checks the edge swipes in
`sway/glassine-gesture.c` (a finger landing alone within 24 px of an armed edge of the output's
box and moving straight inward by the swipe distance; what is no edge swipe: too far from the
edge, an edge set to `nothing`, sideways or outward, too short, a second finger first; and that
the rest of the sequence is swallowed). The touch glue in `sway/input/cursor.c` is not covered.

`ink-popup-test.sh [SWAY]` runs too (Docker): it runs this sway headless in Alpine 3.24 with
`ink-popup-client.c` (a window, a layer surface, input-method popups and a virtual pointer)
and checks the ink lines sway writes to the panel daemon's FIFO: a popup's areas at its
position, cut by what is above it and cutting what is below, following it when it moves and
gone when it unmaps; a layer surface's areas; and that the pointer's press and drag reach
the popup without moving focus. Then `ink-region-client.c` (a window with writing regions and
no ink areas of its own): each region in ink mode is an ink area, following a move without a
new frame, its clip, text mode regions above it, its destruction, the app's own areas (a
region over them wins) and many regions at once; each owner's lines come after its key line
(which stays while the window lives), and a window with regions sends its visible region,
where a stroke a region takes inks past the region's edge. SWAY: a `build-glassine.sh` binary for the host's
architecture (as in CI); without it the container builds this tree. Logs go to
`build-test/ink-popup/`.

`content-hint-test.sh [SWAY]` runs too (Docker, as `ink-popup-test.sh`): the content hints of
the ink protocol's versions 4 and 5. This sway headless with the glassine-epd output,
`glassine-epd-sink.c` as the panel daemon and `content-hint-client.c` as the app: a commit said
to be a page or a step of a movement has its kind and the window's place in its FRAME (also
with the output turned), the commit after it says nothing and its FRAME is byte for byte as
long as before version 4, an unknown value and a version 3 client say nothing, and a hint for
a commit that changes nothing is not carried to the next one. Flash and ui are said too, and
not by a version 4 client; where two commits of a surface, or of two surfaces, meet in one
frame the stronger kind wins (flash, page, motion, ui).

`handwriting-test.sh [SWAY]` runs too (Docker, as `ink-popup-test.sh`): the pen interface's
global, its capabilities without the service, and with a stand-in service that the test
starts through sway (its channel on fd 3) the capabilities it gives, the surface it is told
of with the app's pid, the surface's choices and its end. Headless sway has no tablet, so
the strokes themselves are tested with `handwriting-standin.sh`: it builds
`handwriting-standin.c`, a Wayland server with `glassine-handwriting.c` and a stand-in pen on
stdin (the host's C compiler, libwayland-server, json-c), which GlassineOS/handwriting's
tests run the service and the client library against.

`handwriting-regions-test.sh` runs too (the host's C compiler, libwayland, json-c,
wayland-scanner, python3): the writing regions of the pen interface's version 2 through the
stand-in compositor, with `handwriting-regions-client.c` as the app and
`handwriting-regions-service.py` as the service: the regions bit only for a version 2 manager,
each stroke to the region it starts in (in its coordinates, also when it ends in another), the
higher layer and then the newer region where they overlap, no stroke outside every region or
outside a clip, a stroke dropped when its region is removed mid-stroke, raw strokes and no
service traffic for a private region and a drawing region (reading off), no stroke in text mode,
values with their word layout, set words and gone strokes, data parts over 2048 bytes, a scroll
that sends the service nothing, a strike-through as the region's gesture, reports, stored ink
handed back (numbers, value, state; strokes alone), the units from the output's px per mm, 40
empty regions costing the service nothing, a region that becomes private forgotten and sending
nothing more, the region's ink (also a stroke written while the service was away, in writing
order) handed to a restarted service, and a service without regions getting no region op.

`epd-output-test.sh [SWAY]` runs too (Docker, as `ink-popup-test.sh`): the glassine-epd output
on panels of other sizes. This sway headless with `glassine-epd-sink.c` as the panel daemon
and `epd-output-client.c` as the app: the mode, the size in mm and the daemon's buffers
without and with `GLASSINE_EPD_SIZE` / `GLASSINE_EPD_MM` (values that aren't two positive
numbers keep the default), and a fullscreen window at a fractional scale, whose whole buffer
is handed to the daemon as it is, and one a row or a column short is composited. The sink
refuses what the daemon refuses (`-R`): a window whose memfd can be sealed is scanned out, one
whose memfd can't, or whose pixels are XBGR, is composited and shown. Logs go to
`build-test/epd-output/`.

`output-density-test.sh` runs too (the host's C compiler): the output key, the person's
density file and which reported physical sizes count (`sway/glassine-output-density.c`).

`ui-scale-test.sh [SWAY [BASE]]` runs too (Docker, as `ink-popup-test.sh`): fractional output
scales. It runs this sway headless with an output of 1404x1872 at the scales 1.6, 1.8, 2.4,
0.8 and 2 (and with the output elsewhere in the layout, turned by 90, 180 and 270 degrees,
and at 2.6, where the nearest whole number is 3) and `ui-scale-client.c` as a whole-scale-only client and as a fractional one, whose
buffers have a value of their own in every pixel, and compares screenshots (wlr-screencopy)
with them byte for byte: the scale the client is told (the nearest whole number; the
fractional scale), a tiled window's and a floating window's configure size and pixels, a
fractional client's buffer that is a pixel larger or smaller than its box (cut, or its last
row drawn twice, never scaled), a commit with a small damage box, a subsurface, an xdg
popup, pointer positions in the client's own coordinates (also in a drag), a window of one
size only, a window moved between two outputs of different scales, an output's scale changed
under a window, and the reported physical size in `get_outputs`. BASE: a sway built from the
tree before a change; the scale 2 cases then run on both, and what the client is told and
three screenshots of the whole output must be the same. Not covered: touch and tablet
positions (headless sway has neither), the GLES renderer (the test uses pixman). Logs go to
`build-test/ui-scale/`.

`shm-seal-test.sh` runs too (curl, patch and a C compiler): it builds wlroots' `util/shm.c`
with our patches and checks that the pixman renderer's buffers take `F_SEAL_SHRINK`, as the
panel daemon requires, and that the backend's memfds (the cursor) allow sealing.

`renderer-lost-test.sh [SWAY]` runs (Docker, a render node, and the host's `/dev/dma_heap/system` for the heap
allocator when it exists): this sway headless on the GLES grey output with `GLASSINE_TEST_RENDERER_LOST=4000` (sway
emits the renderer's `lost` signal every 4 s, as wlroots' GLES pass does on a GPU reset, so the renderer, the
allocator and the swapchains are re-created three times) and `glassine-epd-sink.c` as the panel daemon: sway must
stay alive, the backend reconnect, no buffer may be unsendable ("neither shm nor a single-plane dma-buf" was the
use-after-free of the dma-heap buffers: wlroots/0006 did not emit the buffer's destroy signal), and tagged frames
must keep coming. `WRAP="gdb -batch -ex run -ex bt --args"` runs sway under gdb (a debug build); `HEAP=0`, `FOLD=0`,
`LOST_MS=` vary the case.

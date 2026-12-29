#!/bin/sh
# Host test of "an app opens in one repaint" (GlassineOS/shell specs/030-first-picture): what a new
# window is told before it draws, the placeholder's place, `glassine_next`, a plain background
# without swaybg. Runs this sway headless (pixman) in an Alpine 3.24 container and drives
# first-picture-client.c; the cases are in first-picture-run.sh.
# first-picture-test.sh SWAY: a sway-glassine built by build-glassine.sh for this architecture.
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
BIN=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
# swaymsg is Alpine's own: it only speaks the IPC protocol
docker run --rm -v "$BIN":/sway-bin:ro -v "$D":/s:ro alpine:3.24 sh -c '
apk add -q build-base pkgconf wayland-dev wayland-protocols wlr-protocols sway jq grim basu cairo gdk-pixbuf json-c libevdev libinput \
    libxkbcommon linux-pam pango pcre2 libseat libdisplay-info xcb-util-wm xcb-util-renderutil xwayland lcms2 mesa-gles mesa-egl mesa-gbm eudev-libs >/dev/null
SWAY=/sway-bin SWAYMSG=swaymsg sh /s/test/first-picture-run.sh'

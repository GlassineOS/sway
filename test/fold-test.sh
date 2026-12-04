#!/bin/sh
# fold-test.sh [TRIALS]: builds our wlroots (wlroots/setup.sh) and sway/glassine-epd-pass.c in an
# Alpine 3.24 container with the host's render node (/dev/dri/renderD128, or RENDER_NODE), and runs
# fold-test.c twice, luma and luminance (the formula is read once per process): the grey output's
# separate table pass against the table folded into the compositing shaders (wlroots 0012) over the
# same scenes, byte for byte, opaque pixels and blended ones counted apart. Exit 77: no GPU.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
NODE=${RENDER_NODE:-/dev/dri/renderD128}
docker run --rm --device "$NODE" -e RENDER_NODE="$NODE" -v "$D/..":/s:ro alpine:3.24 sh -ec '
apk add -q build-base meson ninja pkgconf curl libdrm-dev mesa-dev mesa-dri-gallium mesa-egl mesa-gbm mesa-gles pixman-dev \
    wayland-dev wayland-protocols libinput-dev eudev-dev libxkbcommon-dev libseat-dev hwdata-dev libdisplay-info-dev \
    lcms2-dev linux-headers >/dev/null
mkdir -p /tmp/t/sway && cd /tmp/t
cp -r /s/wlroots wlroots-patches
sh wlroots-patches/setup.sh /tmp/t >/dev/null
cd subprojects/wlroots
meson setup build -Dwerror=false -Dexamples=false -Drenderers=gles2 -Dbackends= -Dxwayland=disabled -Dcolor-management=disabled \
    -Dsession=disabled -Dlibliftoff=disabled -Ddefault_library=static --buildtype=release >/dev/null
ninja -C build >/dev/null
cd /tmp/t
cc -O2 -Wall -o fold-test /s/test/fold-test.c /s/sway/glassine-epd-pass.c -I/s/sway \
    -Isubprojects/wlroots/include -Isubprojects/wlroots/build/include $(pkg-config --cflags pixman-1 wayland-server libdrm gbm) -DWLR_USE_UNSTABLE \
    subprojects/wlroots/build/libwlroots-0.20.a $(pkg-config --libs pixman-1 wayland-server wayland-client libdrm gbm egl glesv2 xkbcommon libdisplay-info lcms2 libinput libudev) -lm
rc=0
echo "== luma"; ./fold-test ${1:-40} || rc=$?
echo "== luminance"; GLASSINE_EPD_GREY_LUM=1 ./fold-test ${1:-40} || rc=$?
exit $rc' sh "$@"

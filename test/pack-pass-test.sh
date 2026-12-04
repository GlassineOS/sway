#!/bin/sh
# pack-pass-test.sh [SHADERDIR] [TRIALS]: runs pack-pass-test.c (the plain table pass against the
# pack pass, byte for byte) on the host's GPU (/dev/dri/renderD128, or RENDER_NODE). Needs a C
# compiler and EGL, GLES 2/3 and GBM development files. SHADERDIR: wlroots' render/gles2/shaders
# with our patches; without it, wlroots 0.20.2 is fetched into a temporary directory and
# ../wlroots/0*.patch applied. Exit 77: no usable GPU.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/pack-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
SH=${1:-}
if [ -z "$SH" ]; then
    curl -sfL https://gitlab.freedesktop.org/wlroots/wlroots/-/archive/0.20.2/wlroots-0.20.2.tar.gz | tar xz -C "$T"
    for p in "$D"/../wlroots/0*.patch; do patch -d "$T/wlroots-0.20.2" -p1 -s < "$p"; done
    SH=$T/wlroots-0.20.2/render/gles2/shaders
fi
mkdir -p "$D/../build-test"
${CC:-cc} -O2 -Wall -o "$D/../build-test/pack-pass-test" "$D/pack-pass-test.c" -lEGL -lGLESv2 -lgbm -lm
"$D/../build-test/pack-pass-test" "$SH" "${2:-60}"

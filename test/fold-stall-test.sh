#!/bin/sh
# fold-stall-test.sh [SWAY]: this sway headless on a GLES renderer (Docker, the host's render node,
# /dev/dri/renderD128 or RENDER_NODE) with the grey output, the table folded into the compositing
# against the separate pass: the same pictures byte for byte, tagged frames. See fold-stall-run.sh.
# Logs and pictures under build-test/fold-stall/ (git-ignored). Exit 77: no render node.
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
NODE=${RENDER_NODE:-/dev/dri/renderD128}
[ -e "$NODE" ] || { echo "no render node"; exit 77; }
OUT=$D/build-test/fold-stall
mkdir -p "$OUT"
BIN=
if [ -n "${1:-}" ]; then
    BIN="-v $(cd "$(dirname "$1")" && pwd)/$(basename "$1"):/sway-bin:ro"
fi
# shellcheck disable=SC2086
docker run --rm -e KEEP="${KEEP:-15}" --device "$NODE" $BIN -e HOST_UID="$(id -u)" -v "$D":/s:ro -v "$OUT":/out alpine:3.24 sh /s/test/fold-stall-run.sh

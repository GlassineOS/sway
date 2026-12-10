#!/bin/sh
# renderer-lost-test.sh [SWAY]: this sway headless on a GLES renderer (Docker, the host's render node, /dev/dri/renderD128 or RENDER_NODE) with the grey output;
# GLASSINE_TEST_RENDERER_LOST makes it lose its renderer every few seconds (the GPU reset path), a fake panel daemon answers.
# See renderer-lost-run.sh. Logs under build-test/renderer-lost/ (git-ignored). Exit 77: no render node.
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
NODE=${RENDER_NODE:-/dev/dri/renderD128}
[ -e "$NODE" ] || { echo "no render node"; exit 77; }
OUT=$D/build-test/renderer-lost
mkdir -p "$OUT"
BIN=
if [ -n "${1:-}" ]; then
    BIN="-v $(cd "$(dirname "$1")" && pwd)/$(basename "$1"):/sway-bin:ro"
fi
# shellcheck disable=SC2086
HEAP_DEV=; [ -e /dev/dma_heap/system ] && HEAP_DEV="--device /dev/dma_heap/system"
# shellcheck disable=SC2086
docker run --rm --cap-add SYS_PTRACE --security-opt seccomp=unconfined -e WRAP="${WRAP:-}" -e HEAP="${HEAP:-1}" -e FOLD="${FOLD:-1}" -e LOST_MS="${LOST_MS:-4000}" --device "$NODE" $HEAP_DEV $BIN -e HOST_UID="$(id -u)" -v "$D":/s:ro -v "$OUT":/out alpine:3.24 sh /s/test/renderer-lost-run.sh

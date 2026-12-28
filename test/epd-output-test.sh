#!/bin/sh
# Host test of the glassine-epd output for panels of other sizes: GLASSINE_EPD_SIZE (the
# mode), GLASSINE_EPD_MM (the size in mm the output reports) and that only pictures of the
# whole mode reach the panel daemon. Runs this sway headless (pixman) in an Alpine 3.24
# container of the host's architecture, with glassine-epd-sink.c as the panel daemon and
# epd-output-client.c as the app. See epd-output-run.sh for the cases.
# epd-output-test.sh [SWAY]: SWAY = a sway-glassine built by build-glassine.sh for this
# architecture (CI); without it the container builds this tree.
# Logs under build-test/epd-output/ (git-ignored).
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
OUT=$D/build-test/epd-output
mkdir -p "$OUT"
BIN=
if [ -n "${1:-}" ]; then
    BIN="-v $(cd "$(dirname "$1")" && pwd)/$(basename "$1"):/sway-bin:ro"
fi
# shellcheck disable=SC2086
docker run --rm $BIN -e HOST_UID="$(id -u)" -v "$D":/s:ro -v "$OUT":/out alpine:3.24 sh /s/test/epd-output-run.sh

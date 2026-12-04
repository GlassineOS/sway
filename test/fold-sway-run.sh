#!/bin/sh
# The container half of fold-sway-test.sh (Alpine 3.24, as root, a render node): this sway headless on
# the GLES renderer with the grey output (GLASSINE_EPD_GREY=1), glassine-epd-sink.c as the panel daemon
# (it sends a gamma table, 1.8) and content-hint-client.c as the app, once with the table folded into
# the compositing (the default) and once with the separate pass (GLASSINE_EPD_FOLD=0). Checks that
#  - the folded frames carry the table's tag and the pass-less picture is the same bytes as the pass's
#    (the window and the background are opaque, so exact; this covers the redraw the table's arrival asks for),
#  - the picture after a window's change is the same bytes again.
set -eu
apk add -q build-base meson ninja pkgconf basu-dev cairo-dev eudev-dev gdk-pixbuf-dev json-c-dev libevdev-dev \
    libinput-dev libxkbcommon-dev linux-pam-dev pango-dev pcre2-dev wayland-dev wayland-protocols curl \
    librsvg-dev glib-dev libxres-dev linux-headers libdrm-dev mesa-dri-gallium mesa-egl mesa-gbm mesa-gles
cp -r /s /tmp/t
cd /tmp/t
rm -rf build subprojects out-arm64 build-test
WLR=$(sh wlroots/setup.sh /tmp/t)
if [ -e /sway-bin ]; then
    SWAY=/sway-bin
else
    # shellcheck disable=SC2086
    meson setup -Dsd-bus-provider=basu -Dman-pages=disabled -Dswaybar=false -Dswaynag=false $WLR build >/dev/null
    ninja -C build sway/sway >/tmp/ninja.log 2>&1 || { tail -30 /tmp/ninja.log; exit 1; }
    SWAY=/tmp/t/build/sway/sway
fi
G=/tmp/gen
mkdir -p $G
for x in /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml protocols/glassine-ink-v1.xml; do
    n=$(basename "$x" .xml)
    wayland-scanner client-header "$x" $G/$n-client-protocol.h
    wayland-scanner private-code "$x" $G/$n-protocol.c
done
gcc -std=c11 -O2 -Wall -Werror -I$G -o /tmp/client test/content-hint-client.c $G/*-protocol.c -lwayland-client
gcc -O2 -Wall -Werror -Isway -o /tmp/sink test/glassine-epd-sink.c -lm

export XDG_RUNTIME_DIR=/tmp/rt
mkdir -p -m 700 $XDG_RUNTIME_DIR
S=$XDG_RUNTIME_DIR/glassine-epd.sock
rm -rf /out/*
FAIL=0
ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; FAIL=1; }

# run MODE FOLD: the pictures after each step go to /out/MODE-STEP.pgm
run() {
    M=$1
    mkdir -p /out/$M
    /tmp/sink -s $S -g 1.8 -o /out/$M > /out/sink-$M.log 2>&1 &
    SK=$!
    sleep 0.3
    printf "output EPD-1 scale 2\noutput HEADLESS-1 disable\ndefault_border none\nfor_window [app_id=\"content-hint\"] floating enable, move position 20 30\n" >/tmp/sway.conf
    GLASSINE_HANDWRITING_SERVICE= GLASSINE_EPD=1 GLASSINE_EPD_GREY=1 GLASSINE_EPD_FOLD=$2 GLASSINE_EPD_SOCK=$S GLASSINE_EPD_SIZE=800x600 \
        WLR_BACKENDS=headless WLR_RENDERER=gles2 WLR_LIBINPUT_NO_DEVICES=1 $SWAY -c /tmp/sway.conf -d >/out/sway-$M.log 2>&1 &
    SW=$!
    i=0
    while [ ! -S $XDG_RUNTIME_DIR/wayland-1 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    rm -f /tmp/cmd
    mkfifo /tmp/cmd
    WAYLAND_DISPLAY=wayland-1 /tmp/client 4 </tmp/cmd >/out/client-$M.log 2>&1 &
    CL=$!
    exec 3>/tmp/cmd
    i=0
    while ! grep -q "^ready" /out/client-$M.log && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    grep -q "^ready" /out/client-$M.log || { bad "$M: the client did not start"; tail -8 /out/sway-$M.log /out/client-$M.log; return 1; }
    n=0
    for c in "win 100 60" "paint 0 0 100 60 none" "paint 10 10 20 20 none" "paint 30 5 40 40 none"; do
        echo "$c" >&3
        i=0
        while ! grep -q -- "^ok $c\$" /out/client-$M.log && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
        sleep 1
        cp /out/$M/last.pgm /out/$M-$n.pgm 2>/dev/null || bad "$M: no picture after '$c'"
        n=$((n + 1))
    done
    exec 3>&-
    kill $CL $SW $SK 2>/dev/null || true
    wait $CL $SW $SK 2>/dev/null || true
    rm -f $XDG_RUNTIME_DIR/wayland-1* $S
}
run fold 1 || true
run pass 0 || true
grep -q "folded into the composition" /out/sway-fold.log && ok "fold: sway says the table is folded" || bad "fold: no 'folded' in sway's log"
grep -q "folded" /out/sway-pass.log && bad "pass: the separate pass run says folded" || ok "pass: the separate pass"
tags=$(awk '/^BAND/ { print $3 }' /out/sink-fold.log | sort -u | tr '\n' ' ')
echo "fold frame tags: $tags"
case "$tags" in "tag=0 ") bad "fold: every frame went with tag 0";; "") bad "fold: no frames";; *) ok "fold: frames carry a table tag";; esac
last=$(awk '/^BAND/ { print $3 }' /out/sink-fold.log | tail -1)
[ "$last" != "tag=0" ] && ok "fold: the last frame carries a table tag ($last)" || bad "fold: the last frame has no tag"
for n in 0 1 2 3; do
    if [ -f /out/fold-$n.pgm ] && [ -f /out/pass-$n.pgm ] && cmp -s /out/fold-$n.pgm /out/pass-$n.pgm; then ok "step $n: the folded picture equals the pass's byte for byte"
    else bad "step $n: the folded picture differs from the pass's ($(cmp -l /out/fold-$n.pgm /out/pass-$n.pgm 2>&1 | wc -l) bytes)"; fi
done
chown -R "$HOST_UID" /out
if [ $FAIL -eq 0 ]; then echo "fold-sway: all cases passed"; else echo "fold-sway: FAILED"; fi
exit $FAIL

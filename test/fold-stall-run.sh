#!/bin/sh
# The stall probe (fold-stall-test.sh): like fold-sway-run.sh, but the sink answers NEXT at once and DONE KEEP ms
# later (a daemon that keeps a frame), the app paints 300 commits as fast as it can; counts frames and the
# swapchain complaints with the fold and with the pass.
# (Original header:) The container half of fold-sway-test.sh (Alpine 3.24, as root, a render node): this sway headless on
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

run() {
    M=$1
    mkdir -p /out/$M
    /tmp/sink -s $S -g 1.8 -k ${KEEP:-15} > /out/sink-$M.log 2>&1 &
    SK=$!
    sleep 0.3
    printf "output EPD-1 scale 2\noutput HEADLESS-1 disable\ndefault_border none\nfor_window [app_id=\"content-hint\"] floating enable, move position 20 30\n" >/tmp/sway.conf
    GLASSINE_HANDWRITING_SERVICE= GLASSINE_EPD=1 GLASSINE_EPD_GREY=1 GLASSINE_EPD_STATS=1 GLASSINE_EPD_FOLD=$2 GLASSINE_EPD_SOCK=$S GLASSINE_EPD_SIZE=800x600 \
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
    echo "win 100 60" >&3; sleep 1
    t0=$(date +%s%N); echo start >/dev/null
    n=0
    while [ $n -lt 300 ]; do echo "paint 0 0 100 60 none" >&3; n=$((n + 1)); sleep 0.01; done
    echo "paint 0 0 10 10 none" >&3
    i=0
    while [ $(grep -c "^ok paint" /out/client-$M.log) -lt 301 ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i + 1)); done
    t1=$(date +%s%N)
    sleep 1
    exec 3>&-
    kill $CL $SW $SK 2>/dev/null || true
    wait $CL $SW $SK 2>/dev/null || true
    rm -f $XDG_RUNTIME_DIR/wayland-1* $S
    echo "$M: frames to the sink $(grep -c '^FRAME' /out/sink-$M.log), run $(( (t1 - t0) / 1000000 )) ms, 'No free output buffer slot' $(grep -c 'No free output buffer slot' /out/sway-$M.log), 'giving the oldest back' $(grep -c 'giving the oldest back' /out/sway-$M.log), 'Allocating new swapchain buffer' $(grep -c 'Allocating new swapchain' /out/sway-$M.log), stats: $(grep 'glassine-epd stats' /out/sway-$M.log | tail -1 | sed 's/.*stats: //')"
}
run fold 1
run pass 0
chown -R "$HOST_UID" /out

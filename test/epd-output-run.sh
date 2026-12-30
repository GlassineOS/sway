#!/bin/sh
# The container half of epd-output-test.sh (Alpine 3.24, as root). The cases:
#  1  nothing said: the output is 1404x1872 and 157x209 mm
#  2  GLASSINE_EPD_SIZE and GLASSINE_EPD_MM: the mode, the mm and the daemon's buffers are those
#  3  a GLASSINE_EPD_MM that isn't WxH of two positive numbers: 157x209 mm
#  4  a fullscreen window at a fractional scale: a whole buffer is handed to the daemon as it
#     is; one a row or a column short is composited, so every buffer the daemon gets is the
#     whole mode, and shows the window
#  5  the sink refuses what the daemon refuses (-R): a window whose memfd allows sealing
#     (unsealed, or sealed by the client) is scanned out; one whose memfd does not, or whose
#     pixels are not XRGB/ARGB, is composited and shown
set -eu
apk add -q build-base meson ninja pkgconf basu-dev cairo-dev eudev-dev gdk-pixbuf-dev json-c-dev libevdev-dev \
    libinput-dev libxkbcommon-dev linux-pam-dev pango-dev pcre2-dev wayland-dev wayland-protocols curl \
    librsvg-dev glib-dev libxres-dev linux-headers libdrm-dev sway jq
cp -r /s /tmp/t
cd /tmp/t
rm -rf build subprojects out-arm64 build-test
WLR=$(sh wlroots/setup.sh /tmp/t)      # (also installs what the binary needs to run)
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
for x in /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml /usr/share/wayland-protocols/stable/viewporter/viewporter.xml /usr/share/wayland-protocols/staging/fractional-scale/fractional-scale-v1.xml; do
    n=$(basename "$x" .xml)
    wayland-scanner client-header "$x" $G/$n-client-protocol.h
    wayland-scanner private-code "$x" $G/$n-protocol.c
done
gcc -std=c11 -O2 -Wall -Werror -I$G -o /tmp/client test/epd-output-client.c $G/*-protocol.c -lwayland-client
gcc -O2 -Wall -Werror -Isway -o /tmp/sink test/glassine-epd-sink.c -lm

export XDG_RUNTIME_DIR=/tmp/rt
mkdir -p -m 700 $XDG_RUNTIME_DIR
S=$XDG_RUNTIME_DIR/glassine-epd.sock
rm -rf /out/*
FAIL=0
ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; FAIL=1; }

# one run: $1 = a name for the logs, $2 = GLASSINE_EPD_SIZE, $3 = GLASSINE_EPD_MM (empty: unset)
run() {
    mkdir -p /out/$1
    L=/out/$1/sink.log
    /tmp/sink -R -s $S -o /out/$1 > $L 2>&1 &
    SK=$!
    sleep 0.3
    printf 'output EPD-1 scale 1.6 bg #ffffff solid_color\noutput HEADLESS-1 disable\ndefault_border none\n' >/tmp/sway.conf
    env GLASSINE_HANDWRITING_SERVICE= GLASSINE_EPD=1 GLASSINE_EPD_SOCK=$S ${2:+GLASSINE_EPD_SIZE=$2} ${3:+GLASSINE_EPD_MM=$3} \
        WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 $SWAY -c /tmp/sway.conf -d >/out/$1/sway.log 2>&1 &
    SW=$!
    i=0
    while ! grep -q '^FRAME' $L && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    export SWAYSOCK=$(ls $XDG_RUNTIME_DIR/sway-ipc.*.sock)
}
stop() {
    kill $SW $SK 2>/dev/null || true
    wait $SW $SK 2>/dev/null || true
    rm -f $XDG_RUNTIME_DIR/wayland-1* $XDG_RUNTIME_DIR/sway-ipc.* $S
}
output() {
    swaymsg -r -t get_outputs |
        jq -r '.[] | select(.name == "EPD-1") | "\(.current_mode.width)x\(.current_mode.height) \(.glassine_physical_width)x\(.glassine_physical_height)"'
}
buffers() { awk '/^BUF/ { print $3 }' $L | sort -u | tr '\n' ' '; }
# NAME SIZE MM WANT-SIZE WANT-MM
reports() {
    run "$1" "$2" "$3"
    got=$(output)
    [ "$got" = "$4 $5" ] && ok "$1: the output is $4, $5 mm" || bad "$1: the output is '$got', expected '$4 $5'"
    [ "$(buffers)" = "$4 " ] && ok "$1: the daemon's buffers are $4" || bad "$1: the daemon's buffers are '$(buffers)', expected $4"
    stop
}
reports defaults "" "" 1404x1872 157x209
reports other 1072x1448 91x122 1072x1448 91x122
reports mm-one-number 1072x1448 91 1072x1448 157x209
reports mm-zero 1072x1448 0x122 1072x1448 157x209
reports mm-words 1072x1448 small 1072x1448 157x209

# NAME BW BH [HOW]: a fullscreen window with a buffer of BW x BH on a 1072x1448 panel, at 1.6 (670x905
# layout px: the window covers the panel exactly, so sway offers its buffer itself to the output)
window() {
    run "$1" 1072x1448 91x122
    WAYLAND_DISPLAY=wayland-1 /tmp/client "$2" "$3" ${4:-} >/out/$1/client.log 2>&1 &
    CL=$!
    sleep 2
    grep -q '^shown .* as 670x905' /out/$1/client.log || { bad "$1: the client did not show its window"; cat /out/$1/client.log; }
    # the middle pixel of the last frame: the window's grey
    mid=$(tail -c +"$(($(head -n 1 /out/$1/last.ppm | wc -c) + (724 * 1072 + 536) * 3 + 1))" /out/$1/last.ppm | head -c 3 | od -An -tx1 | tr -d ' \n')
    [ "$mid" = 808080 ] && ok "$1: the last frame shows the window" || bad "$1: the middle of the last frame is '$mid', not the window's 808080"
    grep -q '^REFUSED' $L && bad "$1: the daemon refused a buffer: $(grep '^REFUSED' $L | head -n 1)" || ok "$1: the daemon took every buffer"
}
# the window's own buffer (its rows are 64 bytes longer than 1072 pixels) reached the daemon
scanned() { grep -q '^BUF .* 1072x1448 stride 4352 ' $L; }
done_() {
    kill $CL 2>/dev/null || true
    wait $CL 2>/dev/null || true
    stop
}
# the control: a whole buffer is handed to the daemon as it is, a second one of its buffers
window exact 1072 1448
scanned && [ "$(buffers)" = "1072x1448 " ] &&
    ok "exact: the window's own buffer is handed on" || bad "exact: no scan-out, so the cases below would show nothing: $(grep ^BUF $L)"
done_
window sealed 1072 1448 sealed
scanned && ok "sealed: the window's own buffer is handed on" || bad "sealed: no scan-out: $(grep ^BUF $L)"
done_
for how in unsealable xbgr; do
    window $how 1072 1448 $how
    scanned && bad "$how: the window's own buffer went to the daemon" || ok "$how: the window is composited"
    done_
done
for c in "row-short 1072 1447" "column-short 1071 1448"; do
    set -- $c
    window "$1" "$2" "$3"
    [ "$(buffers)" = "1072x1448 " ] && ok "$1: a $2x$3 buffer: the daemon only gets whole pictures" ||
        bad "$1: a $2x$3 buffer: the daemon's buffers are '$(buffers)'"
    done_
done

chown -R "$HOST_UID" /out
if [ $FAIL -eq 0 ]; then echo "epd-output: all cases passed"; else echo "epd-output: FAILED"; fi
exit $FAIL

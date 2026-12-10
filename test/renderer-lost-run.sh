#!/bin/sh
# The container half of renderer-lost-test.sh (Alpine 3.24, as root, a render node): this sway headless on
# the GLES renderer with the grey output, glassine-epd-sink.c as the panel daemon (it sends a gamma
# table after every HELLO) and content-hint-client.c as the app. GLASSINE_TEST_RENDERER_LOST=MS makes sway
# emit the renderer's "lost" signal every MS (what wlroots' GLES pass does on a GPU reset). Checks that sway
# survives, re-creates its renderer, the backend reconnects, frames keep coming, and the table arrives again.
set -eu
apk add -q build-base meson ninja pkgconf basu-dev cairo-dev eudev-dev gdk-pixbuf-dev json-c-dev libevdev-dev \
    libinput-dev libxkbcommon-dev linux-pam-dev pango-dev pcre2-dev wayland-dev wayland-protocols curl \
    librsvg-dev glib-dev libxres-dev linux-headers libdrm-dev mesa-dri-gallium mesa-egl mesa-gbm mesa-gles gdb valgrind
cp -r /s /tmp/t
cd /tmp/t
rm -rf build subprojects out-arm64 build-test
WLR=$(sh wlroots/setup.sh /tmp/t)
if [ -e /sway-bin ]; then
    SWAY=/sway-bin
else
    # shellcheck disable=SC2086
    meson setup -Dsd-bus-provider=basu -Dman-pages=disabled -Dswaybar=false -Dswaynag=false --buildtype=debug $WLR build >/dev/null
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

/tmp/sink -s $S -g 1.8 -o /out > /out/sink.log 2>&1 &
SK=$!
sleep 0.3
printf "output EPD-1 scale 2\noutput HEADLESS-1 disable\ndefault_border none\nfor_window [app_id=\\"content-hint\\"] floating enable, move position 20 30\\n" >/tmp/sway.conf
GLASSINE_HANDWRITING_SERVICE= GLASSINE_EPD=1 GLASSINE_EPD_GREY=1 GLASSINE_EPD_HEAP=${HEAP:-1} GLASSINE_EPD_FOLD=${FOLD:-1} GLASSINE_EPD_SOCK=$S GLASSINE_EPD_SIZE=800x600 \
    GLASSINE_TEST_RENDERER_LOST=${LOST_MS:-4000} \
    WLR_BACKENDS=headless WLR_RENDERER=gles2 WLR_LIBINPUT_NO_DEVICES=1 ${WRAP:-} $SWAY -c /tmp/sway.conf -d >/out/sway.log 2>&1 &
SW=$!
i=0
while [ ! -S $XDG_RUNTIME_DIR/wayland-1 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
rm -f /tmp/cmd
mkfifo /tmp/cmd
WAYLAND_DISPLAY=wayland-1 /tmp/client 4 </tmp/cmd >/out/client.log 2>&1 &
CL=$!
exec 3>/tmp/cmd
i=0
while ! grep -q "^ready" /out/client.log && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
grep -q "^ready" /out/client.log || { bad "the client did not start"; tail -8 /out/sway.log /out/client.log; }
echo "win 100 60" >&3
# paint for ~14 s: three renderer losses (every 4 s), the connection dropping and coming back each time
n=0
while [ $n -lt 28 ]; do
    echo "paint $((n % 5 * 10)) 0 20 20 none" >&3
    sleep 0.5
    n=$((n + 1))
done
frames_late=$(grep -c "^FRAME\\|^BAND" /out/sink.log || true)
exec 3>&-
if kill -0 $SW 2>/dev/null; then ok "sway is alive after the renderer losses"; else bad "sway died"; fi
n_re=$(grep -c "Re-creating renderer" /out/sway.log || true)
[ "$n_re" -ge 2 ] && ok "the renderer was re-created $n_re times" || bad "re-created $n_re times"
grep -c "^HELLO" /out/sink.log | { read h; [ "$h" -ge 3 ] && ok "the backend reconnected ($h HELLOs)" || bad "the backend reconnected only $h times"; }
grep -q "neither shm nor" /out/sway.log && bad "a buffer was neither shm nor dma-buf" || ok "no unsendable buffer"
last=$(awk '/^BAND/ { print $3 }' /out/sink.log | tail -1)
[ -n "$last" ] && [ "$last" != "tag=0" ] && ok "frames still arrive after the last loss, with the table tag ($last)" || bad "no tagged frame after the last loss ($last)"
grep -q "glassine-epd-sink: backend gone" /out/sink.log && ok "the connection was dropped and made again" || bad "the connection was never re-made"
kill $CL $SW $SK 2>/dev/null || true
wait $CL $SW $SK 2>/dev/null || true
grep -E "glassine|Re-creating|test: renderer|SEGV|Assert" /out/sway.log | cut -c1-200 | head -60
chown -R "$HOST_UID" /out
if [ $FAIL -eq 0 ]; then echo "renderer-lost: all cases passed"; else echo "renderer-lost: FAILED"; fi
exit $FAIL

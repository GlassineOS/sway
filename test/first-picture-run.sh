#!/bin/sh
# The container half of first-picture-test.sh (Alpine 3.24). SWAY and SWAYMSG: the binaries.
set -u
O=/tmp/fp; mkdir -p $O/gen; cd $O
WP=/usr/share/wayland-protocols
for x in $WP/stable/xdg-shell/xdg-shell.xml $WP/stable/viewporter/viewporter.xml $WP/staging/fractional-scale/fractional-scale-v1.xml; do
	n=$(basename "$x" .xml)
	wayland-scanner client-header "$x" gen/"$n"-client-protocol.h
	wayland-scanner private-code "$x" gen/"$n"-protocol.c
done
# (the program's own thing: its listeners take arguments they do not use)
gcc -O2 -Wall -Igen -o win /s/test/first-picture-client.c gen/*.c $(pkg-config --cflags --libs wayland-client)
X=/usr/share/wlr-protocols/unstable/wlr-screencopy-unstable-v1.xml
mkdir -p sc; wayland-scanner client-header $X sc/wlr-screencopy-client-protocol.h; wayland-scanner private-code $X sc/wlr-screencopy.c
gcc -O2 -Wall -Isc -o edges /s/test/screen-edges-client.c sc/wlr-screencopy.c $(pkg-config --cflags --libs wayland-client)
export XDG_RUNTIME_DIR=$O/rt; mkdir -p -m 700 $XDG_RUNTIME_DIR
cat > conf <<'C'
output HEADLESS-1 resolution 1072x1448 scale 2.125 bg #ffffff solid_color
default_border none
gaps inner 20
gaps outer -20
C
# (no swaybg in the PATH's way: a plain colour must not need it)
rm -f $XDG_RUNTIME_DIR/sway-ipc.*
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 $SWAY -d -c conf > sway.log 2>&1 &
for _ in $(seq 50); do ls $XDG_RUNTIME_DIR/sway-ipc.* >/dev/null 2>&1 && break; sleep 0.1; done
SWAYSOCK=$(ls $XDG_RUNTIME_DIR/sway-ipc.*); export SWAYSOCK
WAYLAND_DISPLAY=$(basename "$(ls -d $XDG_RUNTIME_DIR/wayland-? | head -1)"); export WAYLAND_DISPLAY
m() { $SWAYMSG "$@"; }
fail=0
expect() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1"; echo "     got:  $2"; echo "     want: $3"; fail=1; fi; }
# (told the same again, as when the focus changes, is no repaint)
said() { uniq "$1" | awk '/^told/ { if ($0 == t) next; t = $0 } { printf "%s,", $0 }'; }
open_() { n=$1; shift; ./win "$@" > "$n" 2>&1 & sleep 0.5; }
view() { m -t get_tree | jq -r --arg a "$1" '[.. | objects | select(.app_id? == $a)][0] | "\(.rect.x),\(.rect.y) \(.rect.width)x\(.rect.height)"'; }
on() { m -t get_tree | jq -r --arg a "$1" '.. | objects | select(.type? == "workspace") | .name as $n | .. | objects | select(.app_id? == $a) | $n' | head -1; }
here() { m -t get_workspaces | jq -r '.[] | select(.focused) | .name'; }
colour() { grim -t ppm -g "$1 1x1" - | tail -c 3 | od -An -tx1 | tr -d ' \n'; }
closeall() { m '[app_id=".*"] kill' >/dev/null 2>&1 || true; sleep 0.4; }
FULL=504x681

expect "a plain background without swaybg" "$(colour 100,100) $(pgrep swaybg | wc -l)" "ffffff 0"
m 'output HEADLESS-1 bg #202020 solid_color' >/dev/null; sleep 0.2
expect "... another colour at once" "$(colour 100,100)" "202020"
m 'output HEADLESS-1 bg #ffffff solid_color' >/dev/null

# the last pixels, which the layout's whole units do not reach at this scale (grim leaves them out too)
expect "the background reaches the panel's last row and column" "$(./edges)" "1072x1448 right ffffff bottom ffffff"
open_ full app App; m '[app_id="app"] fullscreen enable' >/dev/null; sleep 0.3
expect "... behind a full-screen window too" "$(./edges)" "1072x1448 right ffffff bottom ffffff"
closeall
m 'output HEADLESS-1 scale 2' >/dev/null; sleep 0.2
expect "... nothing changes at a whole scale" "$(./edges)" "1072x1448 right ffffff bottom ffffff"
m 'output HEADLESS-1 scale 2.125' >/dev/null; sleep 0.2

open_ lone app App
expect "a lone window: told its tile first, draws once" "$(said lone)" "told $FULL tiled active,drew $FULL at 255,"

# the app opens on a screen of its own: placeholder, then its window
expect "glassine_next is known" "$(m -r 'glassine_next 2' | jq -c '.[].success')" "true"
open_ ph glassine-placeholder "glassine-ph 0 org.test.Reader reader"
expect "the placeholder: on the new screen, its size first, one picture" "$(on glassine-placeholder) $(here) $(said ph)" "2 2 told $FULL tiled active,drew $FULL at 255,"
expect "... the app on the other screen is not touched" "$(said lone)" "told $FULL tiled active,drew $FULL at 255,told $FULL tiled,"
PH=$(m -t get_tree | jq '.. | objects | select(.app_id? == "glassine-placeholder") | .id')
open_ reader Reader Reader slow 300
sleep 0.4
expect "the app: told the placeholder's size first, one picture" "$(said reader)" "told $FULL tiled active,drew $FULL at 255,"
expect "... in its place, focused, marked with it" "$(on Reader) $(here) $(m -t get_tree | jq -r '.. | objects | select(.app_id? == "Reader") | "\(.focused) \(.marks[0])"')" "2 2 true _glassine_for_$PH"
expect "... the placeholder is told to close and gone" "$(grep -c closed ph) $(on glassine-placeholder)" "1 "
expect "glassine_next is used once" "$(open_ again other Other; on other)" "2"
closeall

# beside another: the app takes the placeholder's half, by the started process alone
m 'workspace 1' >/dev/null
open_ left left Left
open_ ph2 glassine-placeholder "glassine-ph $$ org.test.Unknown"
P=$(view glassine-placeholder); T=$(grep -c told left); D=$(grep -c drew left)
open_ child some-other-id Child
expect "by its process: the placeholder's place and size" "$(view some-other-id)" "$P"
expect "... one picture; the window beside it is told nothing" "$(grep -c drew child) $(($(grep -c told left) - T)) $(($(grep -c drew left) - D))" "1 0 0"
closeall

# what is no tile
open_ ph3 glassine-placeholder "glassine-ph 0 dlg"
open_ dlg dlg Dialog fixed
expect "a window of one size: told none, keeps its own, the placeholder stays" "$(head -2 dlg | cut -d' ' -f1,2 | tr '\n' ',') $(on glassine-placeholder)" "told 0x0,drew 200x100, 1"
closeall
m 'for_window [app_id="pop"] floating enable' >/dev/null
open_ pop pop Pop
expect "a window a rule lets float: told none" "$(head -1 pop | cut -d' ' -f2)" "0x0"
closeall
m 'glassine_next 7' >/dev/null; m 'glassine_next -' >/dev/null
open_ no no No
expect "glassine_next -: withdrawn" "$(on no)" "1"
expect "sway still runs" "$(m -t get_version | jq -r .variant)" "sway"
[ $fail = 0 ] || tail -40 sway.log
m exit >/dev/null 2>&1 || true
exit $fail

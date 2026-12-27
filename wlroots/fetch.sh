#!/bin/sh
# The wlroots source our patches are for, unpacked: fetch.sh DIR gives DIR/wlroots-<version>
# (fetch.sh alone prints the version). A build with its tests fetches it many times and
# wlroots' own server then answers 429, so Alpine's archive of the same file comes first.
# Whichever answers, the file must have the checksum. Needs curl, tar and sha512sum.
set -eu
V=0.20.2
SUM=e96523a2b215e7d1f36bbe5e7fa3e65d15cb87e2f0d9c304d3c2fdc81b0ac0c7202cd955635c01072b34e70f08c6c00fa2cde8c277bd73fcabdcb19f7b579a12
[ $# -gt 0 ] || { echo $V; exit 0; }
F=$1/wlroots-$V.tar.gz
for u in "https://distfiles.alpinelinux.org/distfiles/v3.24/wlroots-$V.tar.gz" \
         "https://gitlab.freedesktop.org/wlroots/wlroots/-/archive/$V/wlroots-$V.tar.gz"; do
    if curl -sfL --retry 3 --max-time 120 -o "$F" "$u" && echo "$SUM  $F" | sha512sum -c - >/dev/null 2>&1; then
        tar xzf "$F" -C "$1"
        rm -f "$F"
        exit 0
    fi
    echo "wlroots/fetch.sh: not from $u" >&2
done
rm -f "$F"
echo "wlroots/fetch.sh: no wlroots-$V.tar.gz with the right checksum" >&2
exit 1

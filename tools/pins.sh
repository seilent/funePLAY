#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

[ $# -eq 2 ] && [ -f "$1/build.sh" ] && [ -f "$2" ] || { echo "usage: tools/pins.sh <funeos audio dir> <third-party.sh>" >&2; exit 2; }
b=$1/build.sh

grep -E '^dr_rev=|^[[:space:]]*"(dr_flac\.h|dr_wav\.h|alac-|libogg-|tremor-|opus-|opusfile-|wavpack-)' "$b" | sed 's/^[[:space:]]*//'
srcs=$(awk '/^fa_srcs=\(/, /\)$/' "$b"; grep 'fa_srcs+=' "$b" || true)
rules=$(awk '/^tubegen\(\) \{/, /alsalib\.cpp/' "$b")
[ -n "$srcs" ] && [ -n "$rules" ] || { echo "pins: no fa_srcs or tubegen to build block in $b" >&2; exit 1; }
[[ ${rules##*$'\n'} == *alsalib.cpp* ]] || { echo "pins: no alsalib.cpp line ends the tubegen block in $b" >&2; exit 1; }
echo "build.sh $(printf '%s\n%s\n' "$srcs" "$rules" | sha256sum | cut -d' ' -f1)"
(cd "$1" && find patches -type f | sort | xargs -r sha256sum)
grep -E '^[a-z0-9]+_(sha|ver|url|rev|pin)=' "$2" | sed 's/^/own /'

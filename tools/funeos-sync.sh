#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

usage() {
    echo "usage: tools/funeos-sync.sh engine <funeos-sha> --audit <file> [--accept]" >&2
    exit 2
}

[ $# -ge 4 ] && [ $# -le 5 ] || usage
case $1 in
    engine) ;;
    *) echo "funeos-sync: unknown set $1" >&2; exit 2 ;;
esac
[ "$3" = --audit ] || usage
audited=$4
[ -f "$audited" ] || { echo "funeos-sync: no audit file $audited" >&2; exit 2; }
accept=0
if [ $# -eq 5 ]; then
    [ "$5" = --accept ] || usage
    accept=1
fi

[ -n "${FUNEOS:-}" ] || { echo "funeos-sync: set FUNEOS to the funeOS checkout" >&2; exit 2; }
funeos=$FUNEOS
full=$(git -C "$funeos" rev-parse --verify "$2^{commit}")

tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT

value() {
    local v
    v=$(sed -nE "s/^constexpr [a-z0-9_ ]+ $2 = ([0-9.]+);\$/\1/p" "$1")
    [ "$(printf '%s\n' "$v" | grep -c .)" -eq 1 ] || { echo "funeos-sync: no single $2 in $1" >&2; exit 1; }
    echo "$v"
}

token() {
    awk -v n="$2" '
        /^inline constexpr Token kTokens\[\] = \{$/ { on = 1; next }
        on && /^};$/ { on = 0 }
        on && /^ *\{"/ { r[i] = NR; v[i++] = $NF }
        $0 ~ "^inline constexpr int32_t " n " = [(]int32_t[)]kTokens[[][0-9]+[]][.]num;$" {
            match($0, /\[[0-9]+\]/)
            k = substr($0, RSTART + 1, RLENGTH - 2)
            at = NR
        }
        END { if (k != "") { x = v[k]; sub(/\},?$/, "", x); print at, k, r[k], x } }' "$1"
}

keys() {
    grep -E '^[[:space:]]*constexpr' "$1" | grep -oE '\bk[A-Z][A-Za-z0-9]*[[:space:]]*(=|\{|\[)' | grep -oE '^k[A-Za-z0-9]+' |
        LC_ALL=C sort -u
}

line() {
    local n
    n=$(P="$2" S="${3:-}" awk '!on && (ENVIRON["S"] == "" || $0 ~ ENVIRON["S"]) { on = 1 } on && $0 ~ ENVIRON["P"] { print NR; exit }' "$1")
    echo "${n:-?}"
}

word() {
    line "$1" "(^|[^A-Za-z0-9_])$2([^A-Za-z0-9_]|\$)" "${3:-}"
}

moved() {
    cmp -s "$1" "$2" && return 1
    echo "funeos-sync: $3 changed: $(sha256sum < "$1" | cut -d' ' -f1) $(awk 'END { print NR }' "$1") lines, now $(sha256sum < "$2" | cut -d' ' -f1) $(awk 'END { print NR }' "$2") lines"
    diff --unchanged-group-format= --old-group-format=$'    old %df-%dl\n' --new-group-format=$'    new %dF-%dL\n' \
        --changed-group-format=$'    old %df-%dl, new %dF-%dL\n' "$1" "$2" || true
    return 0
}

only() {
    LC_ALL=C comm -23 "$1" "$2" | sed 's/^/    only in engine\/android\/board_android.h: /'
    LC_ALL=C comm -13 "$1" "$2" | while read -r k; do echo "    only in $3 at line $(word "$4" "$k" "${5:-}")"; done
}

engine() {
    local set old=engine/funeos/player stop=0 fail=0 f s a b from n e t l k r
    git -C "$funeos" show "$full:player/engine.txt" > "$tmp/engine.txt" 2>/dev/null ||
        { echo "funeos-sync: $full has no player/engine.txt" >&2; exit 1; }
    mapfile -t set < <(grep -v '^$' "$tmp/engine.txt" | LC_ALL=C sort)
    git -C "$funeos" archive "$full" player/tools/engine-board.h player/tools/engine-tokens.h player/tools/rulesid.sh "${set[@]/#/player/}" |
        tar -x -C "$tmp"

    { [ -d "$old" ] && (cd "$old" && find . -type f | sed 's|^\./||' | LC_ALL=C sort); } > "$tmp/old.list" || true
    printf '%s\n' "${set[@]}" > "$tmp/new.list"
    if ! cmp -s "$tmp/old.list" "$tmp/new.list"; then
        echo "funeos-sync: set files removed (<) or added (>) upstream:"
        diff "$tmp/old.list" "$tmp/new.list" || true
        stop=1
    fi
    for f in "${set[@]}"; do
        [ -f "$old/$f" ] || continue
        if moved "$old/$f" "$tmp/player/$f" "player/$f"; then stop=1; fi
    done

    for f in "${set[@]}"; do
        s=$(sha256sum "$tmp/player/$f" | cut -d' ' -f1)
        if ! awk -v s="$s" -v p="player/$f" 'NF == 2 && $1 == s && $2 == p { hit = 1 } END { exit !hit }' "$audited"; then
            echo "funeos-sync: player/$f at $full ($s) is not in the clean audit $audited"
            fail=1
        fi
    done

    a=$(value "$tmp/player/audio/src/engine.h" kFadeMs)
    b=$(value engine/android/sinkramp.h kSinkRampMs)
    awk -v a="$a" -v b="$b" 'BEGIN { exit !(a + 0 == b + 0) }' ||
        { echo "funeos-sync: audio/src/engine.h kFadeMs at line $(word "$tmp/player/audio/src/engine.h" kFadeMs) differs from engine/android/sinkramp.h kSinkRampMs $b"; fail=1; }
    a=$(value "$tmp/player/audio/src/output.cpp" kRampMs)
    b=$(value engine/android/sinkramp.h kSinkGainMs)
    awk -v a="$a" -v b="$b" 'BEGIN { exit !(a + 0 == b + 0) }' ||
        { echo "funeos-sync: audio/src/output.cpp kRampMs at line $(word "$tmp/player/audio/src/output.cpp" kRampMs) differs from engine/android/sinkramp.h kSinkGainMs $b"; fail=1; }
    a=$(value "$tmp/player/audio/src/output.cpp" kVolTickMs)
    b=$(value engine/android/sinkramp.h kSinkTickMs)
    awk -v a="$a" -v b="$b" 'BEGIN { exit !(a + 0 == b + 0) }' ||
        { echo "funeos-sync: audio/src/output.cpp kVolTickMs at line $(word "$tmp/player/audio/src/output.cpp" kVolTickMs) differs from engine/android/sinkramp.h kSinkTickMs $b"; fail=1; }
    b=$(value engine/android/aac_mediacodec.cpp kOpenUnits)
    for f in dec_mp4 dec_adts; do
        a=$(value "$tmp/player/audio/src/$f.cpp" kAacOpenUnits)
        [ "$a" = "$b" ] ||
            { echo "funeos-sync: audio/src/$f.cpp kAacOpenUnits at line $(word "$tmp/player/audio/src/$f.cpp" kAacOpenUnits) differs from engine/android/aac_mediacodec.cpp kOpenUnits $b"; fail=1; }
    done
    while read -r n e; do
        l='' k='' r='' a=''
        t=$(token "$tmp/player/ui/tokens.h" "$n")
        [ -z "$t" ] || read -r l k r a <<< "$t"
        b=$((e))
        if [ -z "$l" ]; then
            echo "funeos-sync: ui/tokens.h $n absent, engine/android/tokens_android.h $n $b"; fail=1
        elif [ -z "$a" ]; then
            echo "funeos-sync: ui/tokens.h $n at line $l names kTokens row $k, absent, engine/android/tokens_android.h $n $b"; fail=1
        elif [ "$a" != "$b" ]; then
            echo "funeos-sync: ui/tokens.h $n at line $l, kTokens row $k at line $r, differs from engine/android/tokens_android.h $n $b"; fail=1
        fi
    done < <(sed -nE 's/^inline constexpr int32_t ([a-z][A-Za-z0-9_]*) = (.+);$/\1 \2/p' engine/android/tokens_android.h)

    keys "$tmp/player/tools/engine-board.h" > "$tmp/board.keys"
    keys engine/android/board_android.h > "$tmp/android.keys"
    if ! cmp -s "$tmp/board.keys" "$tmp/android.keys"; then
        echo "funeos-sync: engine/android/board_android.h keys differ from tools/engine-board.h:"
        only "$tmp/android.keys" "$tmp/board.keys" tools/engine-board.h "$tmp/player/tools/engine-board.h"
        fail=1
    fi

    from=$(cat engine/FUNEOS_FROM 2>/dev/null || true)
    for f in tools/engine-board.h tools/engine-tokens.h tools/rulesid.sh; do
        if [ -n "$from" ] && git -C "$funeos" show "$from:player/$f" > "$tmp/from.h" 2>/dev/null; then
            if moved "$tmp/from.h" "$tmp/player/$f" "player/$f from $from to $full"; then stop=1; fi
        else
            echo "funeos-sync: no player/$f at engine/FUNEOS_FROM ${from:-(none)} to diff against"
            stop=1
        fi
    done

    sed -n '/^struct MemBudget {$/,/^};$/p' "$tmp/player/board/kinds.h" | sed '1d;$d' | sed 's/=[^,;]*//g; s/;.*//' |
        awk -F, '{ n = split($1, w, " "); print w[n]; for (i = 2; i <= NF; i++) { gsub(/ /, "", $i); print $i } }' |
        LC_ALL=C sort > "$tmp/mem.fields"
    grep -oE '\bm\.[a-z_0-9]+ =' engine/android/board_android.h | sed 's/^m\.//; s/ =$//' | LC_ALL=C sort > "$tmp/mem.set"
    if [ ! -s "$tmp/mem.fields" ] || ! cmp -s "$tmp/mem.set" "$tmp/mem.fields"; then
        echo "funeos-sync: the m. fields of engine/android/board_android.h differ from board/kinds.h MemBudget:"
        only "$tmp/mem.set" "$tmp/mem.fields" board/kinds.h "$tmp/player/board/kinds.h" '^struct MemBudget [{]$'
        fail=1
    fi

    tools/pins.sh "$tmp/player/audio" tools/third-party.sh > "$tmp/PINS"
    if ! cmp -s engine/third_party/PINS "$tmp/PINS"; then
        moved engine/third_party/PINS "$tmp/PINS" "the third party pins or build rules of audio/build.sh at $full against engine/third_party/PINS" || true
        echo "funeos-sync: after --accept, rerun tools/third-party.sh and update engine/CMakeLists.txt"
        stop=1
    fi

    git -C "$funeos" show "$full:player/build.sh" > "$tmp/build.sh" 2>/dev/null || true
    a=$(grep -c '^jpeg_ver=' "$tmp/build.sh" || true)
    b=$(grep -c '^jpeg_sha=' "$tmp/build.sh" || true)
    if [ "$a" -ne 1 ] || [ "$b" -ne 1 ]; then
        echo "funeos-sync: player/build.sh at $full holds $a jpeg_ver= and $b jpeg_sha= lines: the jpeg pin form changed, review and rewrite this read"
        fail=1
    else
        a="libjpeg-turbo-$(sed -n 's/^jpeg_ver=//p' "$tmp/build.sh") $(sed -n 's/^jpeg_sha=//p' "$tmp/build.sh")"
        b=$(sed -n 's/^own jpeg_pin="\(.*\)"$/\1/p' engine/third_party/PINS)
        [ "$a" = "$b" ] || { echo "funeos-sync: player/build.sh at $full lines $(line "$tmp/build.sh" '^jpeg_ver=') and $(line "$tmp/build.sh" '^jpeg_sha=') differ from engine/third_party/PINS own jpeg_pin ${b:-missing}"; fail=1; }
    fi
    if [ -n "$from" ] && git -C "$funeos" show "$from:player/build.sh" > "$tmp/from-build.sh" 2>/dev/null; then
        if moved "$tmp/from-build.sh" "$tmp/build.sh" "player/build.sh from $from to $full"; then
            echo "funeos-sync: read the jpeg_c file list and jpeg_config() header seds in those lines at both commits against tools/third-party.sh's copies, copy any change, rerun tools/third-party.sh, then --accept"
            stop=1
        fi
    else
        echo "funeos-sync: no player/build.sh at engine/FUNEOS_FROM ${from:-(none)} to diff against"
        stop=1
    fi

    if [ "$fail" -ne 0 ]; then
        echo "funeos-sync: stopped, pins unchanged" >&2
        exit 1
    fi
    if [ "$accept" -eq 0 ]; then
        [ "$stop" -eq 0 ] && echo "funeos-sync: clean against $full; --accept writes the pins"
        [ "$stop" -ne 0 ] && echo "funeos-sync: stopped, pins unchanged; review, then --accept" >&2
        exit "$stop"
    fi

    rm -rf "${old:?}"
    mkdir -p "$old"
    (cd "$tmp/player" && cp --parents "${set[@]}" "$root/$old/")
    (cd engine/funeos && find player -type f | LC_ALL=C sort | xargs -d '\n' sha256sum) | sha256sum | cut -d' ' -f1 > engine/SET.sha256
    echo "$full" > engine/FUNEOS_FROM
    echo "funeos-sync: pinned $full, set $(cat engine/SET.sha256)"
}

engine

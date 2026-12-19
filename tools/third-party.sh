#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

[ $# -le 1 ] || { echo "usage: tools/third-party.sh [<download dir>]" >&2; exit 2; }
fo=engine/funeos/player/audio
tree=engine/third_party
out=engine/.third_party.new
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}" "${out:?}"' EXIT
dl=${1:-$tmp/dl}
mkdir -p "$dl" "$tmp/src"

dr_rev=dfe8377631000664666519fdb83da193fd8037f4
flac_url=https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_flac.h
wav_url=https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_wav.h
alac_url=https://github.com/macosforge/alac/archive/c38887c5c5e64a4b31108733bd79ca9b2496d987.tar.gz
ogg_url=https://downloads.xiph.org/releases/ogg/libogg-1.3.5.tar.gz
tremor_url=https://gitlab.xiph.org/xiph/tremor/-/archive/820fb3237ea81af44c9cc468c8b4e20128e3e5ad/tremor-820fb3237ea81af44c9cc468c8b4e20128e3e5ad.tar.gz
opus_url=https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz
opusfile_url=https://downloads.xiph.org/releases/opus/opusfile-0.12.tar.gz
wavpack_url=https://github.com/dbry/WavPack/releases/download/5.9.0/wavpack-5.9.0.tar.xz
mp3_sha=997b7ee18de6e6b81e2a83f1ea9fc62aef25c62b28d48db95635f49e65de0a2f
mac_ver=13.46
mac_url=https://monkeysaudio.com/files/MAC_1346_SDK.zip
mac_sha=17359c36099b7e1000da40306905f027088ac798fed1cb5e2405c33aaa030f83
usb_ver=1.0.30
usb_url=https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2
usb_sha=fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf
jpeg_pin="libjpeg-turbo-2.1.5.1 61846251941e5791005fb7face196eec24541fce04f12570c308557529e92c75"
jpeg_url=https://github.com/libjpeg-turbo/libjpeg-turbo/archive/refs/tags/2.1.5.1.tar.gz

pin() {
    local line
    line=$(grep -E "^[[:space:]]*\"$1" "$fo/build.sh" || true)
    [ "$(printf '%s\n' "$line" | grep -c .)" -eq 1 ] || { echo "third-party: no single $1 pin in $fo/build.sh" >&2; exit 1; }
    line=${line#*\"}
    line=${line%\"*}
    echo "$line"
}

get() {
    local url=$1 sha=$2 f
    f=$dl/${url##*/}
    if ! { [ -f "$f" ] && echo "$sha  $f" | sha256sum -c --status; }; then
        curl -sSfL --retry 4 --retry-all-errors -o "$f.part" "$url" ||
            curl -sSfL --http1.1 --retry 4 --retry-all-errors -o "$f.part" "$url"
        echo "$sha  $f.part" | sha256sum -c --status || { echo "third-party: sha256 mismatch for $url" >&2; exit 1; }
        mv "$f.part" "$f"
    fi
    got=$f
}

fetch() {
    local p name sha suf url v
    p=$(pin "$1")
    read -r name sha suf <<< "$p"
    case $name in
        dr_flac.h) url=$flac_url ;;
        dr_wav.h) url=$wav_url ;;
        alac-*) url=$alac_url ;;
        libogg-*) url=$ogg_url ;;
        tremor-*) url=$tremor_url ;;
        opus-*) url=$opus_url ;;
        opusfile-*) url=$opusfile_url ;;
        wavpack-*) url=$wavpack_url ;;
        *) echo "third-party: no url for $name" >&2; exit 1 ;;
    esac
    [ -z "$suf" ] || [[ $url == *."$suf" ]] || { echo "third-party: $url is no $suf, as the $name pin names" >&2; exit 1; }
    v=${name#*-}
    [ "$v" = "$name" ] || [[ $url == *[/-]"$v".tar.* || $url == *[/-]"$v"/* ]] ||
        { echo "third-party: no url line for this version: $name" >&2; exit 1; }
    get "$url" "$sha"
    pinned=$name
}

unpack() {
    fetch "$1"
    tar -C "$tmp/src" -xf "$got"
    [ -d "$tmp/src/$pinned" ] || { echo "third-party: $got has no $pinned" >&2; exit 1; }
    src=$tmp/src/$pinned
    dst=$out/$pinned
}

keep() {
    mkdir -p "$dst"
    {
        (cd "$src" && find . -name '*.h' -type f | sed 's|^\./||')
        printf '%s\n' "$@"
    } | sort -u > "$tmp/keep"
    (cd "$src" && xargs -d '\n' -a "$tmp/keep" cp --parents -t "$root/$dst")
}

sources() {
    printf '%s\n' "$@" > "$dst/SOURCES"
}

mk_list() {
    sed -n "/^$2 = /,/^\$/p" "$1" | grep -o '[A-Za-z0-9_/]*\.c'
}

walk() {
    local name=$1 gen=$2 incs=$3 k p f d n x hit i=0
    shift 3
    local -a queue=("$@")
    local -A seen=()
    while [ "$i" -lt "${#queue[@]}" ]; do
        read -r k p <<< "${queue[$i]}"
        i=$((i + 1))
        [ -z "${seen["$k $p"]:-}" ] || continue
        seen["$k $p"]=1
        f=$p
        if [ "$k" = t ]; then
            [ -f "$src/$p" ] || { echo "third-party: $name has no $p" >&2; exit 1; }
            echo "$p" >> "$tmp/keep"
            f=$src/$p
        fi
        d=$(dirname "$p")
        while read -r n; do
            hit=
            if [ "$k" = s ] && [ -f "$d/$n" ]; then
                hit="s $(realpath -m -s --relative-to=. "$d/$n")"
            elif [[ " $gen " == *" $n "* ]]; then
                continue
            elif [ "$k" = t ] && [ -f "$src/$d/$n" ]; then
                hit="t $(cd "$src" && realpath -m -s --relative-to=. "$d/$n")"
            else
                for x in $incs; do
                    if [ -f "$src/$x/$n" ]; then
                        hit="t $(cd "$src" && realpath -m -s --relative-to=. "$x/$n")"
                        break
                    fi
                done
                if [ -z "$hit" ] && [ "$k" = s ] && [ -f "$src/$n" ]; then
                    hit="t $n"
                fi
            fi
            [ -n "$hit" ] || { echo "third-party: $n, included by $p, is in neither $name, its generated headers nor $d" >&2; exit 1; }
            queue+=("$hit")
        done < <(sed -nE 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*"([^"]+)".*/\1/p' "$f")
    done
}

rm -rf "${out:?}"

dst=$out/dr_libs-$dr_rev
mkdir -p "$dst"
fetch dr_flac.h
patch --fuzz=0 --batch --forward --no-backup-if-mismatch -s -r - -o "$tmp/dr_flac.h" "$got" \
    < "$fo/patches/dr_flac-speed.patch" || { echo "third-party: dr_flac-speed.patch does not apply" >&2; exit 1; }
cp "$tmp/dr_flac.h" "$dst/dr_flac.h"
fetch dr_wav.h
cp "$got" "$dst/dr_wav.h"
get "https://raw.githubusercontent.com/mackron/dr_libs/$dr_rev/dr_mp3.h" "$mp3_sha"
cp "$got" "$dst/dr_mp3.h"

unpack alac-
alac=(codec/ALACDecoder.cpp codec/ALACBitUtilities.c codec/ag_dec.c codec/dp_dec.c codec/matrix_dec.c codec/EndianPortable.c)
keep LICENSE "${alac[@]}"
sed -i -e 's/numSamples |= BitBufferRead( bits, 16 );/&\n\t\t\t\t\tRequireAction( numSamples <= mConfig.frameLength, status = kALAC_ParamError; goto Exit; );/' \
    -e 's/^ \* Copyright (c) 2011 Apple Inc\. All rights reserved\.$/&\n * Changed by seilent: numSamples is checked against the frame length./' \
    "$dst/codec/ALACDecoder.cpp"
[ "$(grep -c 'RequireAction( numSamples <= mConfig.frameLength' "$dst/codec/ALACDecoder.cpp")" -eq 2 ] ||
    { echo "third-party: ALACDecoder.cpp patch failed" >&2; exit 1; }
[ "$(grep -c '^ \* Changed by seilent: numSamples is checked against the frame length\.$' "$dst/codec/ALACDecoder.cpp")" -eq 1 ] ||
    { echo "third-party: ALACDecoder.cpp change notice failed" >&2; exit 1; }
sources "${alac[@]}"

unpack libogg-
keep COPYING src/bitwise.c src/framing.c
sed -e 's/@INCLUDE_INTTYPES_H@/0/; s/@INCLUDE_STDINT_H@/1/; s/@INCLUDE_SYS_TYPES_H@/1/' \
    -e 's/@SIZE16@/short/; s/@USIZE16@/unsigned short/; s/@SIZE32@/int/; s/@USIZE32@/unsigned int/' \
    -e 's/@SIZE64@/long long/; s/@USIZE64@/unsigned long long/' \
    "$src/include/ogg/config_types.h.in" > "$dst/include/ogg/config_types.h"
sources src/bitwise.c src/framing.c

unpack tremor-
tremor=(vorbisfile.c mdct.c block.c window.c synthesis.c info.c floor1.c floor0.c res012.c mapping0.c registry.c codebook.c
    sharedbook.c)
keep COPYING "${tremor[@]}"
patch --fuzz=0 --batch --forward --no-backup-if-mismatch -s -r - -o "$tmp/vorbisfile.c" "$src/vorbisfile.c" \
    < "$fo/patches/tremor-rescale64.patch" || { echo "third-party: tremor-rescale64.patch does not apply" >&2; exit 1; }
cp "$tmp/vorbisfile.c" "$dst/vorbisfile.c"
sources "${tremor[@]}"

unpack opus-
mapfile -t opus < <(mk_list "$src/opus_sources.mk" OPUS_SOURCES; mk_list "$src/silk_sources.mk" SILK_SOURCES
    mk_list "$src/silk_sources.mk" SILK_SOURCES_FIXED; mk_list "$src/celt_sources.mk" CELT_SOURCES)
keep COPYING "${opus[@]}"
sources "${opus[@]}"

unpack opusfile-
keep COPYING src/info.c src/internal.c src/opusfile.c src/stream.c
sources src/info.c src/internal.c src/opusfile.c src/stream.c

unpack wavpack-
wavpack=(src/common_utils.c src/decorr_utils.c src/entropy_utils.c src/open_utils.c src/read_words.c src/unpack.c
    src/unpack_floats.c src/unpack_seek.c src/unpack_utils.c src/tags.c src/unpack_dsd.c)
echo COPYING > "$tmp/keep"
walk "$pinned" "" include "${wavpack[@]/#/t }"
sort -u "$tmp/keep" -o "$tmp/keep"
mkdir -p "$dst"
(cd "$src" && xargs -d '\n' -a "$tmp/keep" cp --parents -t "$root/$dst")
sources "${wavpack[@]}"

get "$mac_url" "$mac_sha"
src=$tmp/src/mac
dst=$out/MAC_SDK-$mac_ver
mkdir -p "$src" "$dst"
unzip -q "$got" -d "$src"
mac=(Source/Shared/BufferIO.cpp Source/Shared/CharacterHelper.cpp Source/Shared/CircleBuffer.cpp Source/Shared/CPUFeatures.cpp
    Source/Shared/CRC.cpp Source/Shared/GlobalFunctions.cpp Source/Shared/MemoryIO.cpp Source/Shared/Semaphore.cpp
    Source/Shared/Thread.cpp Source/Shared/WholeFileIO.cpp Source/Shared/StdLibFileIO.cpp Source/MACLib/APECompress.cpp
    Source/MACLib/APECompressCore.cpp Source/MACLib/APECompressCreate.cpp Source/MACLib/APEDecompress.cpp
    Source/MACLib/APEDecompressCore.cpp Source/MACLib/APEHeader.cpp Source/MACLib/APEInfo.cpp Source/MACLib/APELink.cpp
    Source/MACLib/APETag.cpp Source/MACLib/BitArray.cpp Source/MACLib/FloatTransform.cpp Source/MACLib/MACLib.cpp
    Source/MACLib/MACProgressHelper.cpp Source/MACLib/MD5.cpp Source/MACLib/NewPredictor.cpp Source/MACLib/NNFilter.cpp
    Source/MACLib/NNFilterGeneric.cpp Source/MACLib/Prepare.cpp Source/MACLib/UnBitArray.cpp
    Source/MACLib/UnBitArrayBase.cpp Source/MACLib/WAVInputSource.cpp Source/MACLib/Interim.cpp
    Source/MACLib/Old/NewPredictorOld.cpp Source/MACLib/Old/AntiPredictorOld.cpp
    Source/MACLib/Old/AntiPredictorExtraHighOld.cpp Source/MACLib/Old/AntiPredictorFastOld.cpp
    Source/MACLib/Old/AntiPredictorHighOld.cpp Source/MACLib/Old/AntiPredictorNormalOld.cpp
    Source/MACLib/Old/APEDecompressCoreOld.cpp Source/MACLib/Old/APEDecompressOld.cpp Source/MACLib/Old/UnBitArrayOld.cpp
    Source/MACLib/Old/UnMACOld.cpp)
mac_simd=(Source/MACLib/NNFilterSSE2.cpp Source/MACLib/NNFilterSSE4.1.cpp Source/MACLib/NNFilterAVX2.cpp
    Source/MACLib/NNFilterAVX512.cpp Source/MACLib/NNFilterNeon.cpp)
{
    (cd "$src" && find Source/Shared Source/MACLib -name '*.h' -type f)
    printf '%s\n' License.txt "${mac[@]}" "${mac_simd[@]}"
} | sort -u > "$tmp/keep"
(cd "$src" && xargs -d '\n' -a "$tmp/keep" cp --parents -t "$root/$dst")
sources "${mac[@]}"

get "$usb_url" "$usb_sha"
src=$tmp/src/libusb-$usb_ver
dst=$out/libusb-$usb_ver
tar -C "$tmp/src" -xjf "$got"
[ -d "$src" ] || { echo "third-party: $got has no libusb-$usb_ver" >&2; exit 1; }
mkdir -p "$dst"
usb=(libusb/core.c libusb/descriptor.c libusb/hotplug.c libusb/io.c libusb/sync.c libusb/strerror.c libusb/os/linux_usbfs.c
    libusb/os/events_posix.c libusb/os/threads_posix.c libusb/os/linux_netlink.c)
{
    (cd "$src" && find libusb -name '*.h' -type f)
    printf '%s\n' COPYING android/config.h "${usb[@]}"
} | sort -u > "$tmp/keep"
(cd "$src" && xargs -d '\n' -a "$tmp/keep" cp --parents -t "$root/$dst")
sources "${usb[@]}"

read -r jpeg_name jpeg_hash <<< "$jpeg_pin"
jpeg_version=${jpeg_name#libjpeg-turbo-}
get "$jpeg_url" "$jpeg_hash"
src=$tmp/src/$jpeg_name
dst=$out/$jpeg_name
tar -C "$tmp/src" -xzf "$got"
[ -d "$src" ] || { echo "third-party: $got has no $jpeg_name" >&2; exit 1; }
mkdir -p "$dst"
jpeg_c=(jaricom jcomapi jdapimin jdapistd jdarith jdcoefct jdcolor jddctmgr jdhuff jdinput jdmainct jdmarker jdmaster
    jdmerge jdphuff jdpostct jdsample jerror jidctflt jidctfst jidctint jidctred jmemmgr jquant1 jquant2 jsimd_none
    jutils jcapimin jcapistd jccoefct jccolor jcdctmgr jchuff jcinit jcmainct jcmarker jcmaster jcparam jcphuff
    jcprepct jcsample jfdctflt jfdctfst jfdctint)
jpeg_gen=(jconfig.h jconfigint.h jversion.h)
queue=()
for c in "${jpeg_c[@]}"; do
    queue+=("t $c.c")
done
for f in jmemarena.c jpegio.h render.cpp; do
    if [ -f "engine/funeos/player/lib/$f" ]; then
        queue+=("s engine/funeos/player/lib/$f")
    fi
done
jpeg_lic=(LICENSE.md README.ijg simd/nasm/jsimdext.inc)
printf '%s\n' "${jpeg_lic[@]}" > "$tmp/keep"
walk "$jpeg_name" "${jpeg_gen[*]}" "" "${queue[@]}"
sort -u "$tmp/keep" -o "$tmp/keep"
(cd "$src" && xargs -d '\n' -a "$tmp/keep" cp --parents -t "$root/$dst")
sed -e "s/@JPEG_LIB_VERSION@/62/" -e "s/@VERSION@/$jpeg_version/" -e "s/@LIBJPEG_TURBO_VERSION_NUMBER@/2001005/" \
    -e "s/@BITS_IN_JSAMPLE@/8/" -e "s/#cmakedefine D_ARITH_CODING_SUPPORTED 1/#define D_ARITH_CODING_SUPPORTED 1/" \
    -e "/#cmakedefine/d" "$src/jconfig.h.in" > "$dst/jconfig.h"
sed -e "s/@BUILD@/funeos/" -e "s/@INLINE@/__inline__ __attribute__((always_inline))/" \
    -e "s/@THREAD_LOCAL@/__thread/" -e "s/@CMAKE_PROJECT_NAME@/libjpeg-turbo/" -e "s/@VERSION@/$jpeg_version/" \
    -e "s/@SIZE_T@/__SIZEOF_SIZE_T__/" -e "s/#cmakedefine HAVE_BUILTIN_CTZL/#define HAVE_BUILTIN_CTZL/" \
    -e "/#cmakedefine/d" "$src/jconfigint.h.in" > "$dst/jconfigint.h"
sed -e "s/@COPYRIGHT_YEAR@/2023/" "$src/jversion.h.in" > "$dst/jversion.h"
sources "${jpeg_c[@]/%/.c}" simd/nasm/jsimdext.inc

(cd "$out" && find . -type f | sed 's|^\./||' | sort | xargs -d '\n' sha256sum) > "$tmp/SHA256SUMS"
mv "$tmp/SHA256SUMS" "$out/SHA256SUMS"
tools/pins.sh "$fo" tools/third-party.sh > "$out/PINS"
rm -rf "${tree:?}"
mv "$out" "$tree"
echo "third-party: wrote $tree ($(wc -l < "$tree/SHA256SUMS") files)"

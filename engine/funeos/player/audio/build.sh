#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

here=$(cd "$(dirname "$0")" && pwd)
cache=${FUNEOS_CACHE:-$HOME/.cache/funeos}
what=${1:-all}
lsmode=0
[[ $what == lists ]] && lsmode=2
[[ $what == lists-one ]] && lsmode=1 what=${FUNEOS_LISTS_TARGET:-}
((lsmode != 1)) || exec {lsfd}>&1 1>&2
board=${BOARD:-ap80}
case $board in
    ap80) board_flags=(-DFD_NET=0) out=${2:-$here/out} arch=mips ;;
    v1) board_flags=(-DFD_BOARD_V1 -DFD_NET=1) out=${2:-$here/out}/v1 arch=mips ;;
    r1) board_flags=(-DFD_BOARD_R1 -DFD_NET=1) out=${2:-$here/out}/r1 arch=mips ;;
    a105) board_flags=(-DFD_BOARD_A105 -DFD_NET=1) out=${2:-$here/out}/a105 arch=a64 ;;
    pb) board_flags=(-DFD_BOARD_PB -DFD_NET=0) out=${2:-$here/out}/pb arch=a64g ;;
    dx160) board_flags=(-DFD_BOARD_DX160 -DFD_NET=1) out=${2:-$here/out}/dx160 arch=a64 ;;
    a30) board_flags=(-DFD_BOARD_A30 -DFD_NET=1) out=${2:-$here/out}/a30 arch=a32 ;;
    a40) board_flags=(-DFD_BOARD_A40 -DFD_NET=0) out=${2:-$here/out}/a40 arch=a32 ;;
    a50) board_flags=(-DFD_BOARD_A50 -DFD_NET=0) out=${2:-$here/out}/a50 arch=a32 ;;
    *) echo "build.sh: BOARD $board, want ap80, v1, r1, a105, pb, dx160, a30, a40 or a50" >&2; exit 2 ;;
esac

fa_srcs=(eq eqfit source chunks decoder dec_dr dec_mp3 dec_mp4 dec_adts aac_fdk aac_core dec_caf dec_ogg dec_ape dec_wv dec_dsd alac mp4 caf engine output
    queue session state jack resample ratestage pipesink xfeed width tube stretch)
[[ $board == a105 ]] && fa_srcs+=(jackext prefetch)
[[ $board == pb ]] && fa_srcs+=(namedsink hostvolume)
[[ $board == dx160 ]] && fa_srcs+=(sysmixer)

headers=(
    "dr_flac.h 111144e778f55738db6851cb226015c419e00d04b916a09506d4856d9cff945c"
    "dr_wav.h 03e70c1a2d9787cd7ed3e966c075bea7bac6373f759db9cd7ca9ccdfc4ec4493"
)
demac_rev=a6b7321d9f8b2ec4d4b810391d5eb377b25d850d
demac_copying_sha=a45932c79317d15116eadbf1c9c6fc59117ec3c4621db3a876066defa723963b
demac_files=(
    "crc.c b99e43635d495aba13484df7b7cff59186d0167d873ffa0db9506488036ce413"
    "decoder.c 623cd16fbada395dfecc04b3c6fa7059809bd9bb1de8b00e0808ac06b30127dd"
    "decoder.h f2cb503e4e34abd57bc7f2054517a82626fc09c57e8c8262a70eaf7b9d3fea7e"
    "demac.h d8024e950fd369a822a984bbf1c269d98da66746fa309b5f853d5c14f479120d"
    "demac_config.h 546e04dff692b405f41cd0f0b05c584d730f427de3bd9a9186d51cde97fe4bac"
    "entropy.c 0ce2927d0e1105a9418c830f156013d181bea46fe5b4900d9940367e8399fabb"
    "entropy.h 6ea8f2bd66601f7d280db908d52a0102360b69e71e22d4144f5702025892827d"
    "filter.c f80a0b918d249be23b2a7a36d70f4386e076c088b8cd43c8937c55e4e048c5b5"
    "filter.h fc204b87ee16bae05d23e2bbef25f6f955df7e29073de2e2ec1c1fd4d8ce7863"
    "filter_1280_15.c 98f8197bb3d26b0c3aa23767430b43a27441495ac28942e5477a4665e5fa975f"
    "filter_16_11.c 78a4fe10db045d4f7d368be9c11cc952bbce9b01dd461476703b99c1432d2dfb"
    "filter_256_13.c f813ea4f0d9b26b510e65694ac997806587e406e3d1c609b38a551ef3db195e5"
    "filter_32_10.c fd53bb236d3e0dd910276037251cc067bb7b6b1cd82b5c047bb2151d05dbc685"
    "filter_64_11.c 241d1856e34710944f8fae59daba1dde2a17d28ed396bd003664793bfc40e68b"
    "parser.c 9f37090809e24e0effc0daf0e9c802b5bc3a3f9ae3b2b16c0f7c0a80c829c5b6"
    "parser.h e905d68ed38b75825fd6fdc38dbc5450738d5d853181e3a3dd03128db4dd039c"
    "predictor.c 608eb4b773dfd9ffbfb9ee52a5daa858ea47f50bbf05b46c9c9c4a73ea285cab"
    "predictor.h 09055c5e93ae3fc93ba7dc2b88a985529d035e4800a5ad6d22dcd00c10cc97f4"
    "vector_math_generic.h f09c4b5ed34db0dafb59a3c3e1aa6022d719c52956a9f272d9af457a63432562"
    "vector_math16_mmx.h e084a1b81bcbaca2bc48b948dd4e7b1f86b59395f9e6f6d1626eac162f604504"
)
mad_deb=libmad_0.15.1b-11.debian.tar.xz
mad_deb_sha=be94f0bcce7efddef02c876d9a49d47004f1f78c5428fb020c8ab491ddc881f3
mad_patches=(md_size.diff length-check.patch)
tarballs=(
    "tinyalsa-2.0.0 573ae0b2d3480851c1d2a12503ead2beea27f92d44ed47b74b553ba947994ef1"
    "libmad-0.15.1b bbfac3ed6bfbc2823d3775ebb931087371e142bb0e9bb1bee51a76a6e0078690"
    "fdk-aac-2.0.3 e25671cd96b10bad896aa42ab91a695a9e573395262baed4e4a2ff178d6a3a78"
    "alac-c38887c5c5e64a4b31108733bd79ca9b2496d987 98635ece42fb1c3fceb75eaa4b5164d866e09f0195b3e7ec4085f1123c5e272f"
    "libogg-1.3.5 0eb4b4b9420a0f51db142ba3f9c64b333f826532dc0f48c6410ae51f4799b664"
    "tremor-820fb3237ea81af44c9cc468c8b4e20128e3e5ad 3974455fe776a41615f60e05c85733c1bb78bff310794cbb0236f8af4b44f583"
    "opus-1.5.2 65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1"
    "opusfile-0.12 118d8601c12dd6a44f52423e68ca9083cc9f2bfe72da7a8c1acb22a80ae3550b"
    "wavpack-5.9.0 b5291bc4e6d69ebbd3da3800c5bf4a70f19bb92679b23e09b3b612c1e648d1ff tar.xz"
)

lib_url() {
    local c=$HOME/.config/funeos/audio-libs.conf v
    [[ -f $c && ! -L $c && -O $c ]] ||
        { echo "build.sh: no $c of this user: its '$1 <url>' line names where $1 is fetched from" >&2; exit 1; }
    (((8#$(stat -c %a "$c") & 8#022) == 0)) || { echo "build.sh: $c is group or world writable" >&2; exit 1; }
    v=$(awk -v k="$1" '$1 == k && NF == 2 {print $2; n++} END {exit n != 1}' "$c") ||
        { echo "build.sh: $c holds no single '$1 <url>' line" >&2; exit 1; }
    [[ $v =~ ^https://[!-~]+$ ]] || { echo "build.sh: $c: $1 $v is not an https URL" >&2; exit 1; }
    echo "$v"
}

fetch() {
    local url=$1 dst=$2 sha=$3
    if [[ -f $dst ]] && echo "$sha  $dst" | sha256sum -c --status; then
        return
    fi
    curl -sSfL --http1.1 --retry 4 --retry-all-errors -o "$dst.part" "$url"
    echo "$sha  $dst.part" | sha256sum -c --status || { echo "build.sh: sha256 mismatch for $url" >&2; exit 1; }
    mv "$dst.part" "$dst"
}

lib_fetch() {
    local url
    if [[ -f $2 ]] && echo "$3  $2" | sha256sum -c --status; then
        return
    fi
    url=$(lib_url "$1") || exit 1
    fetch "$url${4:+/$4}" "$2" "$3"
}

unpack() {
    local name=$1 tarball=$2
    [[ -d $cache/src/$name ]] && return
    rm -rf "$cache/src/$name.part"
    mkdir -p "$cache/src/$name.part"
    tar -C "$cache/src/$name.part" -xf "$tarball"
    mv "$cache/src/$name.part/$name" "$cache/src/$name"
    rmdir "$cache/src/$name.part"
}

demac=$cache/src/demac-$demac_rev
mad_key=$(echo "$mad_deb_sha ${mad_patches[*]}" | sha256sum | cut -c1-12)
mad=$cache/src/libmad-0.15.1b-$mad_key
tinyalsa=$cache/src/tinyalsa-2.0.0
fdk=$cache/src/fdk-aac-2.0.3
alac=$cache/src/alac-c38887c5c5e64a4b31108733bd79ca9b2496d987/codec
ogg=$cache/src/libogg-1.3.5
tremor=$cache/src/tremor-820fb3237ea81af44c9cc468c8b4e20128e3e5ad
opus=$cache/src/opus-1.5.2
opusfile=$cache/src/opusfile-0.12
wavpack=$cache/src/wavpack-5.9.0
lic=$out/licenses
if ((lsmode == 0)); then
    mkdir -p "$cache/inc" "$cache/src" "$out"
    for d in "${headers[@]}"; do
        read -r name sha <<<"$d"
        lib_fetch "$name" "$cache/inc/$name" "$sha"
    done
    mkdir -p "$demac"
    for d in "${demac_files[@]}"; do
        read -r name sha <<<"$d"
        lib_fetch demac "$demac/$name" "$sha" "$name"
    done
    lib_fetch demac-copying "$demac/COPYING" "$demac_copying_sha"
    for d in "${tarballs[@]}"; do
        read -r name sha suf <<<"$d"
        [[ $board == pb && $name == tinyalsa-* ]] && continue
        lib_fetch "$name" "$cache/src/$name.${suf:-tar.gz}" "$sha"
        unpack "$name" "$cache/src/$name.${suf:-tar.gz}"
    done

    lib_fetch libmad-debian "$cache/src/$mad_deb" "$mad_deb_sha"
    if [[ ! -d $mad ]]; then
        rm -rf "$mad.part"
        cp -a "$cache/src/libmad-0.15.1b" "$mad.part"
        mkdir "$mad.part/debian.part"
        tar -C "$mad.part/debian.part" -xJf "$cache/src/$mad_deb"
        for p in "${mad_patches[@]}"; do
            patch -d "$mad.part" -p1 --fuzz=0 --batch --forward --no-backup-if-mismatch -s < "$mad.part/debian.part/debian/patches/$p" ||
                { echo "build.sh: libmad $p does not apply" >&2; exit 1; }
        done
        rm -rf "$mad.part/debian.part"
        mv "$mad.part" "$mad"
    fi

    rm -rf "$lic"
    mkdir -p "$lic"
    cp "$mad/COPYING" "$lic/libmad.txt"
    cp "$demac/COPYING" "$lic/libdemac.txt"
    cp "$fdk/NOTICE" "$lic/fdk-aac.txt"
    cp "$alac/../LICENSE" "$lic/alac.txt"
    cp "$ogg/COPYING" "$lic/libogg.txt"
    cp "$tremor/COPYING" "$lic/tremor.txt"
    cp "$opus/COPYING" "$lic/opus.txt"
    cp "$opusfile/COPYING" "$lic/opusfile.txt"
    cp "$wavpack/COPYING" "$lic/wavpack.txt"
    [[ $board == pb ]] || cp "$tinyalsa/NOTICE" "$lic/tinyalsa.txt"
    sed -n '/^This software is available as a choice/,$p' "$cache/inc/dr_flac.h" | sed '$d' > "$lic/dr_libs.txt"
fi

mk_list() {
    ((lsmode == 0)) || { echo "@$2.c"; return 0; }
    sed -n "/^$2 = /,/^\$/p" "$1" | grep -o '[A-Za-z0-9_/]*\.c'
}

fdk_libs=(libAACdec libArithCoding libDRCdec libFDK libMpegTPDec libPCMutils libSACdec libSBRdec libSYS)
fdk_inc=()
for l in "${fdk_libs[@]}"; do
    fdk_inc+=("-I$fdk/$l/include")
done

. "$here/../objects.sh"
tc_vars "$arch"
export SOURCE_DATE_EPOCH=$repro_epoch
repo=$(cd "$here/../.." && pwd)

compile() {
    local o=$1
    shift
    mkdir -p "$(dirname "$o")"
    object "$o" "$@"
}

linkto() {
    local o=$1 f x c k new=0
    local -a h=()
    shift
    if ((lsmode)); then
        lsput binary "$o" "$@"
        return
    fi
    k=${o%/*}/obj/${o##*/}.link
    for f in "$@"; do
        case $f in
            -L*)
                for x in "${f#-L}"/lib*.a "${f#-L}"/lib*.so; do
                    [[ ! -f $x ]] || h+=("$x")
                done ;;
            -Wl,-T,*) h+=("${f#-Wl,-T,}") ;;
            -* | *.o) ;;
            */*) h+=("$f") ;;
        esac
    done
    c=$(printf '%s\n' "$@"; ((${#h[@]} == 0)) || md5sum "${h[@]}" 2>&1)
    if [[ -f $o && -f $k ]] && [[ $(< "$k") == "$c" ]]; then
        for f in "$@"; do
            [[ $f == *.o ]] || continue
            [[ -f $f && ! $f -nt $o ]] || { new=1; break; }
        done
        ((new)) || return 0
    fi
    mkdir -p "${k%/*}"
    rm -f "$k"
    "$@" -o "$o" && printf '%s\n' "$c" > "$k"
}

tubegen() {
    local g=$out/gen ver
    lconf=audio-$board-gen
    if ((lsmode == 0)); then
        ver=$(g++ --version | head -n 1)
        mkdir -p "$g/obj"
    fi
    object "$g/obj/tubegen.o" g++ -std=c++17 -O2 -Wall -Wextra -I"$here/src" -c "$here/tools/tubegen.cpp"
    object "$g/obj/eq.o" g++ -std=c++17 -O2 -Wall -fno-exceptions -c "$here/src/eq.cpp"
    if ((lsmode == 0)) && [[ -f $g/tube_tables.h && -f $g/tubegen.stamp && ! $g/obj/tubegen.o -nt $g/tubegen.stamp &&
        ! $g/obj/eq.o -nt $g/tubegen.stamp ]]; then
        return
    fi
    linkto "$g/tubegen" g++ "$g/obj/tubegen.o" "$g/obj/eq.o"
    ((lsmode == 0)) || return 0
    "$g/tubegen" > "$g/tube_tables.h.tmp"
    cmp -s "$g/tube_tables.h.tmp" "$g/tube_tables.h" 2>/dev/null && rm "$g/tube_tables.h.tmp" ||
        mv "$g/tube_tables.h.tmp" "$g/tube_tables.h"
    touch "$g/tubegen.stamp"
}

build() {
    local target=$1 cc=$2 cxx=$3 strip=$4 arch_flags=$5 sizeof_long=$6
    local obj=$out/$target/obj dev=0 pb=0
    [[ $target == "$arch" ]] && dev=1
    [[ $board == pb ]] && pb=1
    local base=(-O2 -Wall -ffunction-sections -fdata-sections $arch_flags "${board_flags[@]}")
    local list=()
    local s
    lconf=audio-$board-$target
    ((lsmode)) || mkdir -p "$obj"
    if ((lsmode == 0)) && [[ $(cat "$obj/mad/key" 2>/dev/null) != "$mad_key" ]]; then
        rm -rf "$obj/mad"
        mkdir -p "$obj/mad"
        echo "$mad_key" > "$obj/mad/key"
    fi

    for s in "$fdk"/{libAACdec,libArithCoding,libDRCdec,libFDK,libMpegTPDec,libPCMutils,libSACdec,libSBRdec,libSYS}/src/*.cpp; do
        list+=("$cxx|$s|$obj/fdk/${s#$fdk/}.o|-std=gnu++20 -w ${fdk_inc[*]}")
    done
    for s in bit fixed frame huffman layer12 layer3 stream synth timer version; do
        list+=("$cc|$mad/$s.c|$obj/mad/$s.o|-std=gnu23 -w -include stdlib.h -DFPM_64BIT -DOPT_ACCURACY -DSIZEOF_INT=4 -DSIZEOF_LONG=$sizeof_long -DSIZEOF_LONG_LONG=8 -I$mad")
    done
    local agen=$out/$target/gen/alac
    if ((lsmode == 0)); then
        mkdir -p "$agen"
        sed -e 's/numSamples |= BitBufferRead( bits, 16 );/&\n\t\t\t\t\tRequireAction( numSamples <= mConfig.frameLength, status = kALAC_ParamError; goto Exit; );/' \
            "$alac/ALACDecoder.cpp" > "$agen/ALACDecoder.cpp.tmp"
        [[ $(grep -c 'RequireAction( numSamples <= mConfig.frameLength' "$agen/ALACDecoder.cpp.tmp") == 2 ]] ||
            { echo "build.sh: ALACDecoder.cpp patch failed" >&2; exit 1; }
        cmp -s "$agen/ALACDecoder.cpp.tmp" "$agen/ALACDecoder.cpp" 2>/dev/null && rm "$agen/ALACDecoder.cpp.tmp" ||
            mv "$agen/ALACDecoder.cpp.tmp" "$agen/ALACDecoder.cpp"
    fi
    list+=("$cxx|$agen/ALACDecoder.cpp|$obj/alac/ALACDecoder.cpp.o|-std=gnu++17 -w -DTARGET_RT_LITTLE_ENDIAN=1 -I$alac")
    for s in ALACBitUtilities.c ag_dec.c dp_dec.c matrix_dec.c EndianPortable.c; do
        list+=("$cc|$alac/$s|$obj/alac/$s.o|-std=gnu23 -w -DTARGET_RT_LITTLE_ENDIAN=1 -I$alac")
    done
    local dgen=$out/$target/gen/demac
    if ((lsmode == 0)); then
        mkdir -p "$dgen"
        sed -e 's/for (symbol = 0; (uint32_t)counts\[symbol+1\] \* rc->help <= rc->low;/for (symbol = 0; symbol < MODEL_ELEMENTS - 1 \&\& (uint32_t)counts[symbol+1] * rc->help <= rc->low;/' \
            -e 's/uint32_t lim = 1 << (rice->k + 4);/uint32_t lim = rice->k < 28 ? 1u << (rice->k + 4) : 0x80000000u;/' \
            "$demac/entropy.c" > "$dgen/entropy.c.tmp"
        grep -q 'symbol < MODEL_ELEMENTS - 1 && (uint32_t)counts\[symbol+1\]' "$dgen/entropy.c.tmp" &&
            grep -q 'uint32_t lim = rice->k < 28 ? 1u << (rice->k + 4) : 0x80000000u;' "$dgen/entropy.c.tmp" ||
            { echo "build.sh: entropy.c patch failed" >&2; exit 1; }
        cmp -s "$dgen/entropy.c.tmp" "$dgen/entropy.c" 2>/dev/null && rm "$dgen/entropy.c.tmp" || mv "$dgen/entropy.c.tmp" "$dgen/entropy.c"
    fi
    list+=("$cc|$dgen/entropy.c|$obj/demac/entropy.o|-std=gnu23 -w -fwrapv -I$demac")
    for s in crc decoder filter_1280_15 filter_16_11 filter_256_13 filter_32_10 filter_64_11 parser predictor; do
        list+=("$cc|$demac/$s.c|$obj/demac/$s.o|-std=gnu23 -w -fwrapv -I$demac")
    done
    for s in common_utils decorr_utils entropy_utils open_utils read_words unpack unpack_floats unpack_seek \
        unpack_utils tags unpack_dsd; do
        list+=("$cc|$wavpack/src/$s.c|$obj/wavpack/$s.o|-std=gnu23 -w -fwrapv -DENABLE_DSD -I$wavpack/include")
    done
    local ogen=$out/$target/gen/ogg
    if ((lsmode == 0)); then
        mkdir -p "$ogen/ogg"
        sed -e 's/@INCLUDE_INTTYPES_H@/0/; s/@INCLUDE_STDINT_H@/1/; s/@INCLUDE_SYS_TYPES_H@/1/' \
            -e 's/@SIZE16@/short/; s/@USIZE16@/unsigned short/; s/@SIZE32@/int/; s/@USIZE32@/unsigned int/' \
            -e 's/@SIZE64@/long long/; s/@USIZE64@/unsigned long long/' \
            "$ogg/include/ogg/config_types.h.in" > "$ogen/ogg/config_types.h.tmp"
        cmp -s "$ogen/ogg/config_types.h.tmp" "$ogen/ogg/config_types.h" 2>/dev/null && rm "$ogen/ogg/config_types.h.tmp" ||
            mv "$ogen/ogg/config_types.h.tmp" "$ogen/ogg/config_types.h"
    fi
    local ogginc="-I$ogen -I$ogg/include"
    for s in bitwise framing; do
        list+=("$cc|$ogg/src/$s.c|$obj/ogg/$s.o|-std=gnu23 -w $ogginc")
    done
    local tgen=$out/$target/gen/tremor
    if ((lsmode == 0)); then
        mkdir -p "$tgen"
        patch --fuzz=0 --batch --forward --no-backup-if-mismatch -s -r - -o "$tgen/vorbisfile.c.tmp" "$tremor/vorbisfile.c" \
            < "$here/patches/tremor-rescale64.patch" || { echo "build.sh: tremor-rescale64.patch does not apply" >&2; exit 1; }
        cmp -s "$tgen/vorbisfile.c.tmp" "$tgen/vorbisfile.c" 2>/dev/null && rm "$tgen/vorbisfile.c.tmp" ||
            mv "$tgen/vorbisfile.c.tmp" "$tgen/vorbisfile.c"
    fi
    list+=("$cc|$tgen/vorbisfile.c|$obj/tremor/vorbisfile.o|-std=gnu23 -w -I$tremor $ogginc")
    for s in mdct block window synthesis info floor1 floor0 res012 mapping0 registry codebook sharedbook; do
        list+=("$cc|$tremor/$s.c|$obj/tremor/$s.o|-std=gnu23 -w -I$tremor $ogginc")
    done
    local fgen=$out/$target/gen/drflac
    if ((lsmode == 0)); then
        mkdir -p "$fgen"
        patch --fuzz=0 --batch --forward --no-backup-if-mismatch -s -r - -o "$fgen/dr_flac.h.tmp" "$cache/inc/dr_flac.h" \
            < "$here/patches/dr_flac-speed.patch" || { echo "build.sh: dr_flac-speed.patch does not apply" >&2; exit 1; }
        cmp -s "$fgen/dr_flac.h.tmp" "$fgen/dr_flac.h" 2>/dev/null && rm "$fgen/dr_flac.h.tmp" ||
            mv "$fgen/dr_flac.h.tmp" "$fgen/dr_flac.h"
    fi
    local oflags="-std=gnu23 -w -DOPUS_BUILD -DFIXED_POINT -DDISABLE_FLOAT_API -DVAR_ARRAYS -DHAVE_LRINT -DHAVE_LRINTF -I$opus/include -I$opus/celt -I$opus/silk -I$opus/silk/fixed"
    for s in $(mk_list "$opus/opus_sources.mk" OPUS_SOURCES) $(mk_list "$opus/silk_sources.mk" SILK_SOURCES) \
        $(mk_list "$opus/silk_sources.mk" SILK_SOURCES_FIXED) $(mk_list "$opus/celt_sources.mk" CELT_SOURCES); do
        list+=("$cc|$opus/$s|$obj/opus/${s%.c}.o|$oflags")
    done
    for s in info internal opusfile stream; do
        list+=("$cc|$opusfile/src/$s.c|$obj/opusfile/$s.o|-std=gnu23 -w -DOP_FIXED_POINT -DOP_DISABLE_FLOAT_API -DOP_DISABLE_HTTP -DOP_HAVE_LRINTF -I$opusfile/include -I$opus/include $ogginc")
    done
    local inc="-I$here/src -I$fgen -I$cache/inc -I$demac -I$wavpack/include -I$mad -I$alac ${fdk_inc[*]} -I$tremor -I$opusfile/include -I$opus/include $ogginc"
    local fadef="-DFPM_64BIT -DSIZEOF_INT=4 -DSIZEOF_LONG=$sizeof_long -DSIZEOF_LONG_LONG=8" faf
    read -r -a faf <<<"$fadef $inc"
    if ((lsmode == 0)); then
        printf '%s\n' "${faf[@]}" > "$out/$target/fa.flags.tmp"
        cmp -s "$out/$target/fa.flags.tmp" "$out/$target/fa.flags" 2>/dev/null && rm "$out/$target/fa.flags.tmp" ||
            mv "$out/$target/fa.flags.tmp" "$out/$target/fa.flags"
    fi
    for s in "${fa_srcs[@]}"; do
        local x=""
        [[ $s == output || $s == pipesink || $s == resample || $s == ratestage || $s == xfeed || $s == width || $s == tube ||
            $s == namedsink ]] &&
            x="-fno-exceptions -fno-rtti"
        [[ $s == tube ]] && x+=" -I$out/gen"
        [[ $s == eq || $s == eqfit ]] && x=-fno-exceptions
        list+=("$cxx|$here/src/$s.cpp|$obj/fa/$s.o|-std=c++17 $x -Wextra -Wno-unused-parameter $fadef $inc")
    done
    ((pb && dev)) && list+=("$cxx|$here/src/alsalib.cpp|$obj/fa/alsalib.o|-std=c++17 -fno-exceptions -fno-rtti -Wextra -Wno-unused-parameter -DFD_ALSALIB $inc")
    ((pb)) || list+=("$cxx|$here/src/alsa.cpp|$obj/fa/alsa.o|-std=c++17 -fno-exceptions -fno-rtti -Wextra -Wno-unused-parameter $inc -I$tinyalsa/include")

    if ((!pb)); then
        local gen=$out/$target/gen
        if ((lsmode == 0)); then
            local psed=(-e 's/int err = pcm_sync_ptr(pcm, 0);/int err = pcm_sync_ptr(pcm, SNDRV_PCM_SYNC_PTR_APPL | SNDRV_PCM_SYNC_PTR_AVAIL_MIN);/')
            if [[ $target == mips || $target == a32 ]]; then
                mkdir -p "$gen/inc/sound"
                local sysroot
                sysroot=$("$cc" -print-sysroot)
                sed 's/^#define __snd_timespec\t\t\ttimespec$/struct __snd_timespec { __s32 tv_sec; __s32 tv_nsec; };/' \
                    "$sysroot/usr/include/sound/asound.h" > "$gen/inc/sound/asound.h.tmp"
                grep -q 'struct __snd_timespec { __s32' "$gen/inc/sound/asound.h.tmp" || { echo "build.sh: asound.h patch failed" >&2; exit 1; }
                mv "$gen/inc/sound/asound.h.tmp" "$gen/inc/sound/asound.h"
                psed+=(-e 's/\*tstamp = pcm->mmap_status->tstamp;/tstamp->tv_sec = pcm->mmap_status->tstamp.tv_sec; tstamp->tv_nsec = pcm->mmap_status->tstamp.tv_nsec;/')
            fi
            mkdir -p "$gen"
            sed "${psed[@]}" "$tinyalsa/src/pcm.c" > "$gen/pcm.c.tmp"
            [[ $(grep -c 'pcm_sync_ptr(pcm, SNDRV_PCM_SYNC_PTR_APPL | SNDRV_PCM_SYNC_PTR_AVAIL_MIN)' "$gen/pcm.c.tmp") == 1 ]] &&
                [[ ($target != mips && $target != a32) || $(grep -c 'tstamp->tv_sec = pcm->mmap_status' "$gen/pcm.c.tmp") == 2 ]] ||
                { echo "build.sh: pcm.c patch failed" >&2; exit 1; }
            cmp -s "$gen/pcm.c.tmp" "$gen/pcm.c" 2>/dev/null && rm "$gen/pcm.c.tmp" || mv "$gen/pcm.c.tmp" "$gen/pcm.c"
        fi
        local tinc="-I$gen/inc -I$tinyalsa/include -I$tinyalsa/src"
        list+=("$cc|$gen/pcm.c|$obj/tinyalsa/pcm.o|-std=gnu23 -w $tinc")
        list+=("$cxx|$here/src/alsamixer.cpp|$obj/fa/alsamixer.o|-std=c++17 -fno-exceptions -fno-rtti -Wextra -Wno-unused-parameter $inc -I$tinyalsa/include")

        if ((dev)); then
            for s in pcm_hw mixer mixer_hw limits snd_card_plugin; do
                list+=("$cc|$tinyalsa/src/$s.c|$obj/tinyalsa/$s.o|-std=gnu23 -w $tinc")
            done
            list+=("$cxx|$here/src/play.cpp|$obj/fa/play.o|-std=c++17 -Wextra -Wno-unused-parameter $inc -I$tinyalsa/include")
            list+=("$cxx|$repo/player/lib/util.cpp|$obj/lib/util.o|-std=c++17 -Wextra -Wno-unused-parameter $fadef $inc")
        fi
    fi

    [[ $what != gen && $what != gen-dev ]] || return 0
    local item c src o flags ver
    ((lsmode)) || ver="$("$cxx" --version | head -n 1) $("$cc" --version | head -n 1) sde=$SOURCE_DATE_EPOCH"
    for item in "${list[@]}"; do
        IFS='|' read -r c src o flags <<<"$item"
        read -r -a fl <<<"$flags"
        pool compile "$o" "$c" "${base[@]}" "${fl[@]}" -c "$src"
    done
    drain

    local libobjs=("$obj/@find:fdk,mad,alac,ogg,tremor,opus,opusfile,demac,wavpack") fa_objs
    ((lsmode)) || mapfile -t libobjs < <(find "$obj/fdk" "$obj/mad" "$obj/alac" "$obj/ogg" "$obj/tremor" "$obj/opus" \
        "$obj/opusfile" "$obj/demac" "$obj/wavpack" -name '*.o' | sort)
    fa_objs=()
    for s in "${fa_srcs[@]}"; do
        fa_objs+=("$obj/fa/$s.o")
    done
    local ldflags=(-Wl,--gc-sections -lpthread)
    ((dev)) && ldflags=(-static -Wl,-T,"$here/src/rt.ld" "${ldflags[@]}")
    if ((pb)); then
        ((lsmode == 0)) || return 0
        local o nm=${strip%strip}nm
        for o in "${fa_objs[@]}" "${libobjs[@]}"; do
            ! grep -qxE 'pcm_open|pcm_params_get|mixer_open' < <("$nm" -a "$o" | awk '{print $NF}') ||
                { echo "build.sh: $o has a tinyalsa symbol" >&2; exit 1; }
        done
        echo "build.sh: $out/$target"
        return 0
    fi
    if ((dev)); then
        local tobjs=("$obj/@find:tinyalsa")
        ((lsmode)) || mapfile -t tobjs < <(find "$obj/tinyalsa" -name '*.o' | sort)
        local play_objs=("$obj/fa/play.o" "$obj/lib/util.o" "$obj/fa/alsa.o" "$obj/fa/alsamixer.o" "${fa_objs[@]}" "${libobjs[@]}" "${tobjs[@]}")
        linkto "$out/$target/funeos-play" "$cxx" $arch_flags "${play_objs[@]}" "${ldflags[@]}" \
            -Wl,-Map,"$out/$target/funeos-play.map"
        local roots=(-Wl,-u,@roots) sym vobjs=("$obj/fa/alsa.o" "$obj/fa/pipesink.o" "$obj/fa/alsamixer.o")
        [[ " ${fa_srcs[*]} " != *" sysmixer "* ]] || vobjs+=("$obj/fa/sysmixer.o")
        if ((lsmode == 0)); then
            roots=()
            while read -r sym; do
                roots+=("-Wl,-u,$sym")
            done < <("${strip%strip}objdump" -r "${vobjs[@]}" |
                awk -v r="$tc_reloc" '/^RELOCATION RECORDS FOR/ {v = /_ZTVN2fa(8AlsaSink|8PipeSink|8NullSink|9RouteSink)E/
                    m = /_ZTVN2fa(9AlsaMixer|8SysMixer)E/} (v || (m && $3 ~ /10route_kept/)) && $2 == r {print $3}' |
                grep -vE 'D[012]Ev')
        fi
        linkto "$out/$target/rt-probe" "$cxx" $arch_flags -static -nostdlib -Wl,--gc-sections \
            -Wl,-e,_ZN2fa6Engine11output_mainEPv "${roots[@]}" "${play_objs[@]}" \
            -Wl,--start-group -lc -lgcc -Wl,--end-group -Wl,-Map,"$out/$target/rt-probe.map"
        ((lsmode == 0)) || return 0
        python3 "$here/tools/rtcheck.py" "$out/$target/rt-probe.map" "$out/$target/funeos-play.map" || exit 1
        "$strip" "$out/$target/funeos-play"
        repro_check "$repo" "$cache" "$out" -- "$out/$target/funeos-play"
        cp "$here/../../bench/device/player.sh" "$out/$target/"
    fi
    echo "build.sh: $out/$target"
}

lists_all() {
    local t
    lsdir=$(mktemp -d)
    trap 'rm -rf "${lsdir:?}"' EXIT
    for t in host asan tsan "$arch"; do
        env FUNEOS_LISTS_TARGET="$t" "$BASH" "$here/build.sh" lists-one > "$lsdir/$t" 2> "$lsdir/$t.err" ||
            { cat "$lsdir/$t.err" >&2; echo "build.sh: lists for audio $board $t failed" >&2; exit 1; }
    done
    {
        cat "$lsdir/host"
        for t in asan tsan "$arch"; do
            awk -v g="audio-$board-gen" '$1 != g' "$lsdir/$t"
        done
    } | lsnorm "$out" @aout "$cache" @cache "$repo" @repo > "$lsdir/all"
    lsfold "$lsdir/all"
}

if ((lsmode == 2)); then
    lists_all
    exit 0
fi
if ((lsmode == 0)); then
    cmp -s <("$BASH" "$here/build.sh" lists) <(awk -v b="audio-$board-" 'index($1, b) == 1' "$here/../board/configs.txt") ||
        { echo "build.sh: player/board/configs.txt does not hold what audio/build.sh lists for $board," \
            "run player/tools/configs.sh --lists (no compile, any host)" >&2
            exit 1; }
fi
((lsmode == 0)) || set -f
tubegen
if [[ $what == "$arch" || $what == all || $what == gen-dev ]]; then
    if ((lsmode == 0)); then
        fetch "$tc_url" "$cache/$tc_name.tar.xz" "$tc_sha"
        tc_unpack
    fi
    bin=$cache/$tc_name/bin
    root=
    if [[ $arch == a64g ]]; then
        sysroot_unpack
        root=" --sysroot=$sysroot"
    fi
    build "$arch" "$bin/$tc_host-gcc" "$bin/$tc_host-g++" "$bin/$tc_host-strip" \
        "${tc_cpu[*]} -ffile-prefix-map=$repo=. -ffile-prefix-map=$cache=cache -ffile-prefix-map=$out/$arch/gen/drflac=gen/drflac$root" "$tc_long"
fi
if [[ $what == host || $what == all || $what == gen ]]; then
    build host gcc g++ strip "" 8
fi
if [[ $what == asan ]]; then
    build asan gcc g++ strip "-fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer -g -ffile-prefix-map=$repo=." 8
fi
if [[ $what == tsan ]]; then
    build tsan gcc g++ strip "-fsanitize=thread -fno-omit-frame-pointer -g -ffile-prefix-map=$repo=." 8
fi

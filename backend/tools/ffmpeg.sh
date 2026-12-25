#!/bin/bash
# Builds libaeffmpeg: the parts of FFmpeg that read and decode music, as a shared library of its own, under the LGPL.
#
# usage: tools/ffmpeg.sh TARGET [WORK_DIR]
#   TARGET     one of the targets in tools/target.sh. The result goes to vendor/ffmpeg/out/TARGET.
#   WORK_DIR   (.ffmpeg-build) keeps downloads, sources and object files for the next run.
#
# The sources of FFmpeg and libopus are downloaded and checked against the SHA-256 sums below. Needs zig, make, curl, perl and patch, and for Android
# NDK=<folder of the Android NDK>. For x86-64, NASM is built from a pinned release if it is not installed. JOBS sets the number of parallel jobs.
#
# For tests:
#   SAN=address   builds static archives with a sanitiser, with FFmpeg's own function names, and leaves them in WORK_DIR.
#                 CC names the compiler (clang), SAN_FLAGS adds flags.
#   OPUS=native   uses FFmpeg's own Opus decoder instead of libopus.
set -e
tools=$(cd "$(dirname "$0")" && pwd); v=${tools%/*}/vendor/ffmpeg; target=$1; mkdir -p "${2:-${tools%/*}/.ffmpeg-build}"; work=$(cd "${2:-${tools%/*}/.ffmpeg-build}" && pwd); jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
version=9.1; sum=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
nasm_version=2.16.03; nasm_sum=1412a1c760bbd05db026b6c0d1657affd6631cd0a63cddb6f73cc6d4aa616148
opus_version=1.6.1; opus_sum=6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1
demuxers=aac,ac3,aiff,amr,ape,asf,au,caf,dsf,dts,dtshd,eac3,flac,iff,loas,matroska,mlp,mov,mp3,mpc,mpc8,mpegts,ogg,shorten,spdif,tak,truehd,tta,voc,w64,wav,wv,xwma
parsers=aac,aac_latm,ac3,amr,dca,flac,mlp,mpegaudio,opus,tak,vorbis
decoders=aac,aac_latm,ac3,adpcm_ima_qt,adpcm_ima_wav,adpcm_ms,alac,amrnb,amrwb,ape,dca,dsd_lsbf,dsd_lsbf_planar,dsd_msbf,dsd_msbf_planar,dst,eac3,flac,mlp,mp1float,mp2float,mp3float,mpc7,mpc8,\
pcm_alaw,pcm_f32be,pcm_f32le,pcm_f64be,pcm_f64le,pcm_mulaw,pcm_s16be,pcm_s16be_planar,pcm_s16le,pcm_s16le_planar,pcm_s24be,pcm_s24le,pcm_s24le_planar,pcm_s32be,pcm_s32le,pcm_s32le_planar,pcm_s8,pcm_s8_planar,pcm_u8,\
shorten,speex,tak,truehd,tta,vorbis,wavpack,wmalossless,wmapro,wmav1,wmav2
# libopus is the reference decoder. FFmpeg's own fails 3 of the 12 test vectors of RFC 8251.
if [ "$OPUS" = native ]; then decoders=$decoders,opus; else decoders=$decoders,libopus; fi

# These files are compiled for speed: the ones where decoders spend their time, and the ones every packet passes through. -O3 is used only where it saves
# instructions. Everything else is compiled for size (-Oz), which halves it. The measurements are in docs/measurements.md.
fast='*/tx.c|*/tx_float.c|*/crc.c|*/float_dsp.c|*/mpegaudiod*.c|*/dct32*.c|*/aacdec.c|*/aacdec_float.c|*/aacsbr.c|*/aacps*.c|*/sbrdsp*.c|*/vorbis*.c|*/wavpack.c|*/apedec.c|*/lossless_audiodsp.c|*/tta*.c|*/takd*.c|*/mlp*.c|*/ac3d*.c|*/dsd*.c|*/synth_filter.c|*/libavcodec/opus/*|celt/*|silk/*|src/opus*|*/audiodsp.c|*/mpc*.c|*/wma.c|*/wmadec.c|*/wmalosslessdec.c|*/libavformat/demux.c|*/aviobuf.c|*/libavcodec/decode.c|*/libavcodec/packet.c|*/libavutil/buffer.c|*/libavutil/mem.c|*/libavutil/frame.c|*/refstruct.c|*/flac*.c'
fastest='*/flacdec.c|*/flacdsp.c|*/alac*.c|*/mpegaudiodec_float.c|*/aacdec.c|*/aacdec_float.c'
. "$tools/target.sh"; check() { echo "$1  $2" | { sha256sum -c 2> /dev/null || shasum -a 256 -c; } > /dev/null || { echo "$2 is not what it should be"; exit 1; }; }

src=$work/ffmpeg-$version; stamp=$(cat "$tools/ffmpeg.sh" "$v"/patches/*.patch | cksum)
if [ "$(cat "$src/.ready" 2>/dev/null)" != "$stamp" ]; then
    [ -f "$work/ffmpeg-$version.tar.xz" ] || curl -sSfL -o "$work/ffmpeg-$version.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$version.tar.xz"
    check $sum "$work/ffmpeg-$version.tar.xz"
    rm -rf "$src"; tar xf "$work/ffmpeg-$version.tar.xz" -C "$work"
    for p in "$v"/patches/*.patch; do patch -s -p1 -d "$src" < "$p"; done
    # Remove text that nothing here reads: the help of the options, the names of their values, and the descriptions of codecs that are not audio.
    perl -0pi -e 's/(\n *\{ *"[^"]*", *)(?:"(?:[^"\\]|\\.)*"\s*)+/$1NULL/g; s/.*AV_OPT_TYPE_CONST.*\n//g' "$src/libavcodec/options_table.h" "$src/libavformat/options_table.h" "$src/libswresample/options.c"
    perl -0pi -e 's/\n    \{\n        \.id [^{}]*?AVMEDIA_TYPE_(?:VIDEO|SUBTITLE|DATA|ATTACHMENT)(?:[^{}]|\{[^{}]*\})*?\n    \},//g' "$src/libavcodec/codec_desc.c"
    echo "$stamp" > "$src/.ready"
fi
case $target in *x86_64) if [ -z "$SAN" ] && ! command -v nasm > /dev/null; then
    if [ ! -x "$work/nasm-$nasm_version/nasm" ]; then
        curl -sSfL -o "$work/nasm.tar.xz" "https://www.nasm.us/pub/nasm/releasebuilds/$nasm_version/nasm-$nasm_version.tar.xz"
        check $nasm_sum "$work/nasm.tar.xz"
        tar xf "$work/nasm.tar.xz" -C "$work"; (cd "$work/nasm-$nasm_version" && ./configure > /dev/null && make -j"$jobs" nasm > /dev/null 2>&1)
    fi
    PATH=$work/nasm-$nasm_version:$PATH
fi;; esac

build=$work/build-$target${SAN:+-san}${OPUS:+-$OPUS}; mkdir -p "$build"; cd "$build"
# Every function the engine calls gets the prefix aeff_, and nothing else is exported, so another FFmpeg in the same program cannot be mixed up with this one.
# vendor/ffmpeg/functions.txt is the list, and names.h renames the functions for the compiler. For macOS and iOS see the link step below.
functions=$(grep -v '^#' "$v/functions.txt" | tr -s ' ' '\n' | sed '/^$/d' | sort -u); prefix=aeff_
case $target in macos*|ios*) prefix=aeffi_;; esac; [ -n "$SAN" ] && prefix=
names() { echo "/* made by tools/ffmpeg.sh */"; for f in $functions; do echo "#define $f $1$f"; done; }
names aeff_ > names.h
# before.h is included before every FFmpeg source file. It removes the log messages, a tenth of the library, except in builds with a sanitiser.
{ [ -z "$prefix" ] || names $prefix; [ -n "$SAN" ] && echo '#define AE_LOG_C'; echo '#if !defined(__ASSEMBLER__) && defined(HAVE_AV_CONFIG_H) && !defined(AE_LOG_C)'; echo '#include "libavutil/log.h"'
  echo '#define av_log(c, l, ...) ((void)sizeof((av_log)(c, l, __VA_ARGS__), 0))'; echo '#endif'; } > before.h
if [ -n "$SAN" ]; then
    printf '#!/bin/sh\nexec %s "$@" -DCONFIG_SMALL=0\n' "${CC:-clang}" > cc; ar=ar; ranlib=ranlib
    flags="-g -O1 -fsanitize=$SAN -fno-omit-frame-pointer $SAN_FLAGS"; conf="$conf --disable-x86asm --disable-inline-asm --extra-ldflags=-fsanitize=$SAN"
else
    flags="-ffunction-sections -fdata-sections"
    case $target in windows*) ;; *) flags="$flags -fno-unwind-tables -fno-asynchronous-unwind-tables";; esac # Windows needs its unwind tables
    case $target in macos*|ios*) flags="$flags -fvisibility=hidden";; esac
    cat > cc <<E
#!/bin/sh
for a; do shift; case \$a in -Wl,-dynamic,*|-Wl,--nxcompat*|-Wl,--pic-exe*|-Wl,--image-base*) ;; *) set -- "\$@" "\$a";; esac; done # not known to zig, or done anyway. After the loop a is the source file, which comes last
case \$a in
    */log.c) set -- "\$@" -DAE_LOG_C -DCONFIG_SMALL=1;;
    */tx.c|*/crc.c|*/flacdsp.c|*/mlp.c) set -- "\$@" -DCONFIG_SMALL=0;; # large tables where they help
    *) set -- "\$@" -DCONFIG_SMALL=1;;
esac
case \$a in $fastest) set -- "\$@" -O3;; $fast) set -- "\$@" -O2;; *) set -- "\$@" -Os -Xclang -Oz;; esac
exec $cc "\$@"
E
fi
rm -f ar ranlib; printf '#!/bin/sh\nexec %s "$@"\n' "$ar" > ar; printf '#!/bin/sh\nexec %s "$@"\n' "$ranlib" > ranlib
case $target in macos*|ios*) u=_;; *) u=;; esac
printf '#!/bin/sh\necho 0 D %sff_extern\n' $u > nm # configure runs nm to see how symbols are named, and zig has no nm
printf '#!/bin/sh\nexec %s "$@"\n' "$(command -v zig > /dev/null && echo zig cc || echo cc)" > host-cc; chmod +x cc ar ranlib nm host-cc
want=$(cat "$tools/ffmpeg.sh" "$tools/target.sh" cc before.h | cksum)$flags
if [ "$OPUS" != native ]; then
    o=$work/opus-$target${SAN:+-san}
    if [ "$(cat "$o/.ready" 2>/dev/null)" != "$want" ]; then
        [ -f "$work/opus.tar.gz" ] || curl -sSfL -o "$work/opus.tar.gz" "https://downloads.xiph.org/releases/opus/opus-$opus_version.tar.gz"
        check $opus_sum "$work/opus.tar.gz"
        rm -rf "$o"; mkdir -p "$o/src"; tar xf "$work/opus.tar.gz" -C "$o/src" --strip-components=1
        (cd "$o/src" && ./configure --host=$host --prefix="$o" --disable-shared --with-pic --disable-doc --disable-extra-programs CC="$build/cc" AR="$build/ar" RANLIB="$build/ranlib" CFLAGS="$flags" \
            && make -j"$jobs" install) > "$o/log" 2>&1 || { tail -5 "$o/log"; exit 1; }
        echo "$want" > "$o/.ready"
    fi
    # configure finds libopus through pkg-config. This stand-in answers, so pkg-config need not be installed.
    printf '#!/bin/sh\ncase "$*" in *--cflags*) echo "-I%s/include/opus";; *--libs*) echo "-L%s/lib -lopus -lm";; *--version*) echo 1.0;; *--modversion*) echo %s;; esac\n' "$o" "$o" $opus_version > pkg-config; chmod +x pkg-config
    conf="$conf --enable-libopus --pkg-config=$build/pkg-config"; opus=$o/lib/libopus.a; cp "$o/src/COPYING" "$v/COPYING.opus"
fi
if [ "$(cat .ready 2>/dev/null)" != "$want" ]; then
    rm -rf lib* ffbuild h src config* Makefile # "make distclean" can leave old object files behind
    "$src/configure" --disable-everything --disable-programs --disable-doc --disable-avdevice --disable-swscale --disable-avfilter --disable-network --disable-autodetect --disable-debug --disable-hwaccels \
        --disable-pixelutils --disable-iamf --disable-stripping --enable-static --disable-shared --enable-pic --enable-cross-compile --cc="$build/cc" --host-cc="$build/host-cc" --ar="$build/ar" --ranlib="$build/ranlib" --nm="$build/nm" \
        --optflags=" " --extra-cflags="$flags -include $build/before.h" --enable-demuxer=$demuxers --enable-parser=$parsers --enable-decoder=$decoders $conf > configure.log 2>&1 || { tail -5 configure.log; exit 1; }
    # CONFIG_SMALL is set for each file by the cc script above. The configuration text contains folder names of this computer. glibc has sysctl but no
    # header for it, and WASI has no real mmap.
    perl -pi -e 's/^#define CONFIG_SMALL.*//; s/^(#define FFMPEG_CONFIGURATION).*/$1 "see tools\/ffmpeg.sh"/; s/HAVE_(SYSCTL|MMAP) 1/HAVE_$1 0/' config.h
    echo "$want" > .ready
fi
grep -q '#define CONFIG_GPL 0' config.h && grep -q '#define CONFIG_NONFREE 0' config.h || { echo "not LGPL"; exit 1; }
make -j"$jobs" > make.log 2>&1 || { grep -m5 -i error make.log; exit 1; }
[ -z "$SAN" ] || exit 0 # the tests link the archives directly
./cc -std=c17 -DHAVE_AV_CONFIG_H -fPIC $flags -w -include before.h -I. -I"$src" -c "$tools/leave_out.c" -o leave_out.o

out=$v/out/$target; new=$build/out; rm -rf "$new"; mkdir -p "$new/lib" "$new/include"
u() { for f in $functions; do echo "$1$f$2"; done; }
objects="leave_out.o -Wl,--start-group libavformat/libavformat.a libavcodec/libavcodec.a libswresample/libswresample.a libavutil/libavutil.a $opus -Wl,--end-group -lm"
case $target in
    linux*|android*)
        { echo '{ global:'; u aeff_ ';'; echo 'local: *; };'; } > exports
        all() { link ./cc "--no-eh-frame-hdr $ld" -shared -s -o "$new/lib/$lib" -Wl,-soname,$lib -Wl,-Bsymbolic -Wl,--gc-sections -Wl,--version-script=exports -Wl,-z,defs $(u -Wl,-u,aeff_) $objects; };;
    windows*)
        { echo EXPORTS; u aeff_; } > exports.def
        all() { ./cc -shared -s -o "$new/lib/$lib" exports.def -Wl,--gc-sections -Wl,--out-implib,"$new/lib/aeffmpeg.lib" $objects; };;
    macos*|ios*) # The linker for these targets exports either everything or nothing. So the functions are hidden under the prefix aeffi_, and one
        # visible jump per function leads to them.
        case $target in *x86_64) jump=jmp;; *) jump=b;; esac
        { echo .subsections_via_symbols; for f in $functions; do echo ".globl _aeff_$f"; echo ".p2align 2"; echo "_aeff_$f: $jump _aeffi_$f"; done; } > exports.S
        all() { ./cc -shared -s -o "$new/lib/$lib" -Wl,-install_name,@rpath/$lib -Wl,-dead_strip exports.S $(echo $objects | sed "s/-Wl,--[a-z]*-group//g"); };;
    wasm32) # a separate module that shares memory and function table with the engine: see bindings/web/SOUND.md
        all() { link ./cc "--import-memory --import-table --table-base=8192 --stack-first -z stack-size=524288 --initial-memory=4194304 --max-memory=1073741824 --shared-memory" -mexec-model=reactor -s -o "$new/lib/$lib" -Wl,--gc-sections $(u -Wl,--export=aeff_) $objects; };;
esac
all > link.log 2>&1 || { grep -v '^[a-z.]*-\?ld' link.log | tail -5; exit 1; }
compiler() { case $cc in zig*) echo zig; zig version;; *) $cc --version | head -1;; esac; }
if grep -qF "$work" "$new/lib/$lib"; then echo "the library names a folder of this computer"; exit 1; fi
make install-headers DESTDIR="$build/h" > /dev/null; cp -r h/usr/local/include/* "$new/include/"; cp names.h "$new/include/aeffmpeg_names.h"
{ echo "FFmpeg $version, LGPL 2.1 or later, built by tools/ffmpeg.sh for $target with $(compiler | xargs)"; [ "$OPUS" = native ] || echo "with libopus $opus_version"; } > "$new/BUILD.txt"
mkdir -p "$v/out"; rm -rf "$out"; mv "$new" "$out"
echo "$(wc -c < "$out/lib/$lib" | tr -d " ") $target/lib/$lib"

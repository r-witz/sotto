#!/bin/bash
# Builds the audio engine (src/audio*) for one target, without the rest of the library.
#
# usage: ports/build.sh TARGET [OUT_DIR]
#   TARGET    one of the targets in tools/target.sh. Android needs NDK=<folder of the Android NDK>.
#   OUT_DIR   (zig-out/TARGET) receives include/, lib/libae.a, the shared library, and the libaeffmpeg that both need.
#             For wasm32 there is ae.wasm instead of the shared library: see bindings/web/SOUND.md.
#
# libaeffmpeg is built first if it is missing. WORK (.ffmpeg-build) keeps object files for the next run. JOBS sets the number of parallel jobs.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); target=$1; tools=$here/tools; work=${WORK:-$here/.ffmpeg-build}; out=${2:-$here/zig-out/$target}; ff=$here/vendor/ffmpeg/out/$target
mkdir -p "$work" "$out/lib" "$out/include"; work=$(cd "$work" && pwd); out=$(cd "$out" && pwd); export ZIG_LOCAL_CACHE_DIR=$work/zig-cache; . "$tools/target.sh"
[ -f "$ff/lib/$lib" ] || "$tools/ffmpeg.sh" "$target" "$work"
# No fused or relaxed floating point, so the samples are the same on every target.
flags="-std=gnu11 -O2 -g0 -ffile-prefix-map=$here/= -fPIC -ffp-contract=off -fno-math-errno -fvisibility=hidden -ffunction-sections -fdata-sections -fno-sanitize=all"
# Our own files stop the program at an access out of bounds or an integer overflow.
ours="-Wall -Wextra -Wshadow -Werror -Wno-unused-parameter -fsanitize=bounds,signed-integer-overflow,shift -fsanitize-trap=all"
theirs="-w -Os -fno-strict-aliasing"; more=; libs=-lm
case $target in
    android*) flags="$flags -DMA_NO_OPENSL"; more="-llog -ldl";; # Android has AAudio since 8.0
    windows*) flags="$flags -Xclang -object-file-name=ae"; more="-lole32";; # without this every object file contains its folder name, even with -g0
    macos*|ios*) case $cc in
        xcrun*) flags="$flags -DMA_NO_RUNTIME_LINKING"; theirs="$theirs -x objective-c"; more="-framework CoreFoundation -framework CoreAudio -framework AudioToolbox"
            case $target in ios*) more="-framework CoreFoundation -framework AudioToolbox -framework AVFoundation";; esac;;
        *) flags="$flags -DMA_NO_COREAUDIO"; echo "$target without sound: that needs the headers of Apple, on a Mac";; esac;;
    wasm32) flags="$flags -DAE_NO_THREADS -DAE_NO_FILES";;
esac
files=$(sed -n '/^const audio_files/,/^};/p' "$here/build.zig" | grep -o 'audio_[a-z_]*\.c')
o=$work/engine-$target; rm -rf "$o"; mkdir -p "$o/a" "$o/so"
clean() { for f; do if grep -qF -e "$here" -e "$work" "$f"; then echo "$f names a folder of this computer"; exit 1; fi; done; }
compile() { # kind (a, so), flags
    for f in $files audio_miniaudio.c; do
        case "$target $f" in "wasm32 audio_miniaudio.c") continue;; *miniaudio.c) w=$theirs;; *) w=$ours;; esac
        echo "$cc $flags $2 $w -isystem $ff/include -c $here/src/$f -o $o/$1/$f.o"
    done | xargs -P "${JOBS:-$(getconf _NPROCESSORS_ONLN)}" -I{} sh -c '{}'
}
cp "$here/src/audio.h" "$out/include/"; compile a; rm -f "$out/lib/libae.a"; $ar rcs "$out/lib/libae.a" "$o"/a/*.o
case $target in
    wasm32)
        $cc $flags $ours -c "$here/bindings/web/test/sound/engine.c" -o "$o/engine.o"
        "$here/tools/link_web.sh" "$out/lib/ae.wasm" "$o/engine.o" "$out/lib/libae.a"
        cp "$ff/lib/$lib" "$out/lib/"; clean "$out/lib"/*; ls -l "$out/lib"/*.wasm | awk '{ print $5, $9 }'; exit;;
esac
compile so -DAE_SHARED=1
case $target in
    linux*|android*) name=libae.so; link "$cc" "$ld --no-eh-frame-hdr" -shared -s -o "$out/lib/$name" "$o"/so/*.o -L"$ff/lib" -laeffmpeg $libs $more -Wl,-soname,$name -Wl,--gc-sections -Wl,-z,defs \
            -Wl,--version-script="$here/ports/exports.map" -Wl,-rpath,'$ORIGIN' > "$o/link.log" 2>&1 || { grep error "$o/link.log"; exit 1; };;
    windows*) name=ae.dll; $cc -shared -s -o "$out/lib/$name" "$o"/so/*.o "$ff/lib/aeffmpeg.lib" $more -Wl,--gc-sections -Wl,--out-implib,"$out/lib/ae.lib"; cp "$ff/lib/aeffmpeg.lib" "$out/lib/";;
    *) name=libae.dylib; $cc -shared -s -o "$out/lib/$name" "$o"/so/*.o -L"$ff/lib" -laeffmpeg $more -Wl,-install_name,@rpath/$name -Wl,-rpath,@loader_path -Wl,-dead_strip;;
esac
cp "$ff/lib/$lib" "$out/lib/"; clean "$out/lib"/*; for f in "$out/lib/$name" "$out/lib/$lib"; do echo "$(wc -c < "$f" | tr -d " ") $f"; done

#!/usr/bin/env bash
# Builds libsotto, libaeffmpeg and libsotto_dart into native/out/TARGET, where hook/build.dart finds them.
#
# usage: tool/build.sh [linux-x64] [android-arm64] [android-arm] [android-x64] [ios-arm64] [ios-sim-arm64] [ios-sim-x64]
#        without a target: Linux and Android, on a Mac iOS
#
# Android needs ANDROID_NDK_HOME, iOS a Mac with Xcode. The FFmpeg of the target comes first: tools/ffmpeg.sh of the C library.
# Optional: BACKEND (folder of the C library), OUT (output folder), CACHE (zig's cache folder), JOBS (parallel jobs).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
backend=$(cd "${BACKEND:-$here/../..}" && pwd) out=${OUT:-$here/native/out}
flags=(-std=gnu11 -Os -fPIC -shared -fvisibility=hidden -Wall -Wextra -Wshadow -Werror -I "$backend/include")

# iOS: Apple's compiler makes everything, because zig has no headers of Apple's frameworks. NEVER RUN on a Mac so far.
list() { awk -v start="const $1 = " 'index($0, start) == 1 { on = 1 } on { print } on && /};/ { exit }' "$backend/build.zig" | grep -o '"[^"]*"' | tr -d '"'; }
ios() { # TARGET SDK ARCHITECTURE MINIMUM FFMPEG
    local to=$out/$1 ffmpeg=$backend/vendor/ffmpeg/out/$5 cc=(xcrun --sdk "$2" clang -arch "$3" "$4") link=(-Wl,-dead_strip -Wl,-x -Wl,-rpath,@loader_path)
    [ "$(uname)" = Darwin ] || { echo "build.sh: $1 needs a Mac" >&2; exit 3; }
    [ -f "$ffmpeg/lib/libaeffmpeg.dylib" ] || { echo "build.sh: first $backend/tools/ffmpeg.sh $5" >&2; exit 3; }
    built=$(mktemp -d)
    mkdir -p "$to"
    # The files and their flags are those of build.zig, so that they exist only once.
    group() { # FLAGS FILES...
        local flags=$1; shift
        printf '%s\n' "$@" | xargs -P "${JOBS:-$(getconf _NPROCESSORS_ONLN)}" -I FILE "${cc[@]}" -c -O2 -fPIC -DSOTTO_SHARED=1 $flags "-ffile-prefix-map=$backend=." \
            -isystem "$backend/vendor" -isystem "$ffmpeg/include" "$backend/src/FILE" -o "$built/FILE.o"
    }
    local all="$(list traps) $(list flags)"
    group "$all" $(list files)
    group "$all $(list small_flags)" $(list small_files)
    group "$all $(list audio_flags)" $(list audio_files)
    group "$(list color_flags)" color.c
    group "$(list miniaudio_flags) -x objective-c" audio_miniaudio.c
    cp "$ffmpeg/lib/libaeffmpeg.dylib" "$to/"
    "${cc[@]}" -shared "${link[@]}" -Wl,-install_name,@rpath/libsotto.dylib "$built"/*.o -L "$to" -laeffmpeg \
        -framework AVFoundation -framework AudioToolbox -framework CoreFoundation -framework Foundation -o "$to/libsotto.dylib"
    "${cc[@]}" "${flags[@]}" "${link[@]}" -Wl,-install_name,@rpath/libsotto_dart.dylib "$here/native/sotto_dart.c" "$here/native/ios.c" -L "$to" -lsotto \
        -framework Security -framework CoreFoundation -o "$to/libsotto_dart.dylib"
    rm -r "$built"
}

if [ $# = 0 ]; then
    if [ "$(uname)" = Darwin ]; then set -- ios-arm64 ios-sim-arm64 ios-sim-x64; else set -- linux-x64 android-arm64 android-arm android-x64; fi
fi
for target; do
    case $target in
        linux-x64)     zig=x86_64-linux-gnu.2.28 cc=(zig cc -target x86_64-linux-gnu.2.28) ;;
        android-arm64) zig=aarch64-linux-android.24 cc=aarch64-linux-android24-clang ;;
        android-arm)   zig=arm-linux-androideabi.24 cc=armv7a-linux-androideabi24-clang ;;
        android-x64)   zig=x86_64-linux-android.24 cc=x86_64-linux-android24-clang ;;
        ios-arm64)     ios $target iphoneos arm64 -miphoneos-version-min=14.0 ios-aarch64; continue ;;
        ios-sim-arm64) ios $target iphonesimulator arm64 -mios-simulator-version-min=14.0 ios-sim-aarch64; continue ;;
        ios-sim-x64)   ios $target iphonesimulator x86_64 -mios-simulator-version-min=14.0 ios-sim-x86_64; continue ;;
        *) echo "build.sh: $target is not known" >&2; exit 2 ;;
    esac
    files=("$here/native/sotto_dart.c")
    if [[ $target == android* ]]; then
        cc=("${ANDROID_NDK_HOME:?the folder of the NDK}"/toolchains/llvm/prebuilt/*/bin/"$cc") files+=("$here/native/android.c")
    fi
    built=$(mktemp -d)
    (cd "$backend" && zig build ${JOBS:+"-j$JOBS"} "-Dtarget=$zig" --prefix "$built" ${CACHE:+--cache-dir "$CACHE"})
    mkdir -p "$out/$target"
    cp "$built/lib/libsotto.so" "$built/lib/libaeffmpeg.so" "$out/$target/"
    rm -r "$built"
    "${cc[@]}" "${flags[@]}" -Wl,--gc-sections,--no-undefined,-z,max-page-size=16384 -s "${files[@]}" -Wl,-rpath,'$ORIGIN' -L "$out/$target" -lsotto -o "$out/$target/libsotto_dart.so"
done
ls -l "$out"/*

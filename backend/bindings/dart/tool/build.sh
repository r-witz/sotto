#!/usr/bin/env bash
# Builds libsotto, libaeffmpeg and libsotto_dart into native/out/TARGET, where hook/build.dart finds them.
#
# usage: tool/build.sh [linux-x64] [android-arm64] [android-arm] [android-x64]        without a target: all four
#
# Android needs ANDROID_NDK_HOME. Optional: BACKEND (folder of the C library), OUT (output folder), CACHE (zig's cache folder), JOBS (parallel jobs).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
backend=${BACKEND:-$here/../..} out=${OUT:-$here/native/out}
flags=(-std=gnu11 -Os -fPIC -shared -fvisibility=hidden -Wall -Wextra -Wshadow -Werror -Wl,--gc-sections,--no-undefined,-z,max-page-size=16384 -s -I "$backend/include")

[ $# -gt 0 ] || set -- linux-x64 android-arm64 android-arm android-x64
for target; do
    case $target in
        linux-x64)     zig=x86_64-linux-gnu.2.28 cc=(zig cc -target x86_64-linux-gnu.2.28) ;;
        android-arm64) zig=aarch64-linux-android.24 cc=aarch64-linux-android24-clang ;;
        android-arm)   zig=arm-linux-androideabi.24 cc=armv7a-linux-androideabi24-clang ;;
        android-x64)   zig=x86_64-linux-android.24 cc=x86_64-linux-android24-clang ;;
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
    "${cc[@]}" "${flags[@]}" "${files[@]}" -Wl,-rpath,'$ORIGIN' -L "$out/$target" -lsotto -o "$out/$target/libsotto_dart.so"
done
ls -l "$out"/*

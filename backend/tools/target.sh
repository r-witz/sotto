# The settings of one build target. Sourced by tools/ffmpeg.sh, tools/link_web.sh and the scripts in ports/; it builds nothing itself.
#
# In:   target           one of $targets below
#       NDK              the folder of the Android NDK, for Android only
# Out:  cc, ar, ranlib   the compiler and its tools
#       conf             what FFmpeg's configure needs to know about the target
#       host             the same for the configure of libopus (--host)
#       lib              the file name of the FFmpeg library
#       ld               options for the linker
#       link             a function, see the end of this file
targets="linux-x86_64 linux-aarch64 android-arm64 android-armv7 android-x86_64 windows-x86_64 macos-aarch64 macos-x86_64 ios-aarch64 ios-sim-aarch64 ios-sim-x86_64 wasm32"
lib=libaeffmpeg.so; cpu=; mode=; ld=; ndk=
case $target in
    linux-x86_64)    triple=x86_64-linux-gnu.2.28; conf="--arch=x86_64 --target-os=linux"; host=x86_64-linux-gnu;;
    linux-aarch64)   triple=aarch64-linux-gnu.2.28; conf="--arch=aarch64 --target-os=linux"; host=aarch64-linux-gnu;;
    android-arm64)   conf="--arch=aarch64 --target-os=android"; host=aarch64-linux-gnu; ndk=aarch64-linux-android;;
    android-armv7)   mode=-mimplicit-it=always; conf="--arch=arm --target-os=android"; host=arm-linux-gnueabihf; ndk=armv7a-linux-androideabi;;
    android-x86_64)  conf="--arch=x86_64 --target-os=android"; host=x86_64-linux-gnu; ndk=x86_64-linux-android;;
    windows-x86_64)  triple=x86_64-windows-gnu; conf="--arch=x86_64 --target-os=mingw64"; host=x86_64-w64-mingw32; lib=aeffmpeg.dll;;
    macos-aarch64)   triple=aarch64-macos.11.0; conf="--arch=aarch64 --target-os=darwin"; host=aarch64-apple-darwin; lib=libaeffmpeg.dylib;;
    macos-x86_64)    triple=x86_64-macos.11.0; conf="--arch=x86_64 --target-os=darwin"; host=x86_64-apple-darwin; lib=libaeffmpeg.dylib;;
    ios-aarch64)     triple=aarch64-ios.13.0; conf="--arch=aarch64 --target-os=darwin"; host=aarch64-apple-darwin; lib=libaeffmpeg.dylib;;
    ios-sim-aarch64) triple=aarch64-ios.13.0-simulator; conf="--arch=aarch64 --target-os=darwin"; host=aarch64-apple-darwin; lib=libaeffmpeg.dylib;;
    ios-sim-x86_64)  triple=x86_64-ios.13.0-simulator; conf="--arch=x86_64 --target-os=darwin"; host=x86_64-apple-darwin; lib=libaeffmpeg.dylib;;
    wasm32)          triple=wasm32-wasi; cpu=generic+atomics+bulk_memory+mutable_globals+nontrapping_fptoint+sign_ext+simd128; conf="--arch=wasm32 --target-os=none --disable-pthreads"; host=wasm32-wasi; lib=aeffmpeg.wasm;;
    *) echo "usage: $0 TARGET; one of $targets"; exit 2;;
esac
zig="-target $triple${cpu:+ -mcpu=$cpu}"
cc="zig cc $zig"; ar="zig ar"; ranlib="zig ranlib"
if [ -n "$ndk" ]; then # zig compiles armv7 without hardware floating point, so all Android targets use the NDK's compiler
    llvm=${NDK:?set NDK to the folder of the Android NDK}; llvm=$(echo "$llvm"/toolchains/llvm/prebuilt/*/bin); cc="$llvm/${ndk}26-clang $mode"; ar=$llvm/llvm-ar; ranlib=$llvm/llvm-ranlib
    ld="-z max-page-size=16384 --pack-dyn-relocs=android" # 16 KB pages; packed relocations save 140 KB
fi
case $target in
    macos*|ios*) if [ "$(uname)" = Darwin ]; then # Apple's own compiler and headers
        case $target in macos-*) min=-mmacosx-version-min=11.0; sdk=macosx;; ios-sim*) min=-mios-simulator-version-min=13.0; sdk=iphonesimulator;; *) min=-miphoneos-version-min=13.0; sdk=iphoneos;; esac
        case $target in *x86_64) a=x86_64;; *) a=arm64;; esac
        cc="xcrun --sdk $sdk clang -arch $a $min"; ar="xcrun ar"; ranlib="xcrun ranlib"
    fi;;
esac
# zig has no C library for the iOS simulator: that of macOS serves for both.
case "$target $cc" in "ios-aarch64 "*zig*) echo "zig cannot link for iPhones: this one needs a Mac. ios-sim-aarch64 builds the same code here."; exit 3;; ios*zig*) z=$(zig env | sed -n 's/.*lib_dir = "\(.*\)",/\1/p')/libc; cc="$cc -isystem $z/include/any-darwin-any -L$z/darwin";; esac

# usage: link COMPILER "LINKER_OPTIONS" ARGUMENTS...
# Links with linker options that "zig cc" does not accept: it lets zig link once, then repeats zig's own linker command with the options added.
link() {
    local compiler=$1 more=$2 line; shift 2
    if [ -n "$ndk" ]; then $compiler "$@" $(printf -- '-Xlinker %s ' $more); return; fi
    line=$($compiler "$@" --verbose 2>&1 | tee /dev/stderr | grep -E '^(ld\.lld|wasm-ld) ' | tail -1)
    [ -n "$line" ] || { echo "error: zig cc did not say how it links"; return 1; }
    read -ra line <<< "$line"; zig "${line[@]}" $more
}

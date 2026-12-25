#!/bin/bash
# Runs the tests of the audio engine on another target, and compares the decoded samples of the whole corpus with those of linux-x86_64.
#
# usage: ports/test.sh TARGET WORK [TEST...]
#   TARGET   a target that tools/ffmpeg.sh has built
#   WORK     the folder that tests/audio.sh was given and where it made the test files
#   TEST     samples damage io clicks device life player (default: all of them)
#
# Android targets run on the device or emulator that adb finds (ADB: another adb, DIR: the folder on the device, to which "-TARGET" is added).
# For other targets RUN is the command that starts a program, such as "qemu-aarch64 -L ROOT" or "wine".
# STATIC=1 links the object files into one static program, for qemu without the system libraries of the target. FFWORK is then WORK_DIR of ffmpeg.sh.
set -e
cd "$(dirname "$0")/.."; target=$1; w=$(cd "$2" && pwd); shift 2; list=${*:-samples damage io clicks device life player}; . tools/target.sh
t=$w/$target; mkdir -p "$t" "$w/reference"; export ZIG_LOCAL_CACHE_DIR=$w/zig-cache; link=-Wl,-rpath,'$ORIGIN'; libs=-lpthread
case $target in android*) libs="-llog -ldl";; windows*) libs="-lole32"; exe=.exe;; esac
export FF=$PWD/vendor/ffmpeg/out/$target
if [ -n "$STATIC" ]; then # a linker script under the name of the library, which lists the same object files
    mkdir -p "$t/ff/lib"; ln -sfn "$FF/include" "$t/ff/include"; b=$FFWORK/build-$target; link=-static
    echo "GROUP($b/leave_out.o $b/libavformat/libavformat.a $b/libavcodec/libavcodec.a $b/libswresample/libswresample.a $b/libavutil/libavutil.a $FFWORK/opus-$target/lib/libopus.a)" > "$t/ff/lib/libaeffmpeg.a"; export FF=$t/ff; libs="-lm -ldl"
fi
export CC=$cc LIBS=$libs; flags="-O2 -ffp-contract=off -fno-math-errno -w"
if [ "$(uname)" != Darwin ]; then # a Mac gets the reference samples together with the corpus
    [ -x "$w/samples.host" ] || (unset CC LIBS FF; tests/audio_cc.sh "$w/obj_s" "$w/samples.host" "$flags" ports/samples.c)
    [ -f "$w/reference/.done" ] && [ -z "$(find "$w/corpus" -newer "$w/reference/.done")" ] || { "$w/samples.host" write "$w/reference" "$w"/corpus/*; touch "$w/reference/.done"; }
fi
for p in $list; do
    case $p in samples) f=ports/samples.c;; *) f=tests/test_audio_$p.c;; esac
    tests/audio_cc.sh "$t/obj" "$t/$p$exe" "$flags -DAE_TEST" $f $link
done
case $RUN$target in
    android*)
        d=${DIR:-/data/local/tmp/ae}-$target; adb=${ADB:-adb}; $adb shell "mkdir -p $d/out"; run() { $adb shell "cd $d && rm -rf out/* && ./$*"; }
        $adb push -q --sync "$w/corpus" "$w/tones" $d/ > /dev/null
        case " $list " in *" samples "*) $adb push -q --sync "$w/reference" $d/ > /dev/null;; esac
        $adb push -q $(printf "$t/%s " $list) "$FF/lib/$lib" $d/ > /dev/null;;
    *) cp "$FF/lib/$lib" "$t/" 2> /dev/null || true; d=$w; run() { local p=$1; shift; mkdir -p out; rm -rf out/*; LD_LIBRARY_PATH="$t" $RUN "$t/$p$exe" "$@"; }; cd "$w";;
esac
bad=0
for p in $list; do
    echo "== $target $p"
    case $p in samples) case $RUN$target in android*) run samples check reference 'corpus/*' || bad=1;; *) run samples check reference corpus/* || bad=1;; esac;;
        clicks|device) run $p tones || bad=1;; player) run $p corpus out || bad=1;; *) run $p corpus || bad=1;; esac
done
exit $bad

#!/bin/bash
# Builds tests of the whole library for another processor or system and runs them there. The targets are those of
# tools/target.sh.
# usage: tests/port.sh TARGET WORK [TEST...]
# TEST: a file of tests/ without .c, with its arguments after a colon. The default is "test_sotto:daily".
# android-x86_64: runs on the emulator that adb finds (ADB: another adb).
# android-arm64, android-armv7: set RUN to the command that starts a program, such as "qemu-arm". The program is then
# linked into one file, which needs FFWORK, the WORK folder of tools/ffmpeg.sh.
# ios-sim-aarch64, macos-*: only linked, and without sound, which would need the headers of Apple.
# NDK: the folder of the Android NDK.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); target=$1; work=$2; shift 2; [ $# -gt 0 ] || set -- test_sotto:daily
. "$here/tools/target.sh"; ff=$here/vendor/ffmpeg/out/$target; o=$work/$target; mkdir -p "$o"
flags="-O2 -std=gnu11 -DSO_TEST -DMA_NO_OPENSL -isystem $here/vendor -isystem $ff/include -ffp-contract=off -fno-math-errno"
case $target in ios*|macos*) flags="$flags -DMA_NO_COREAUDIO -DSOTTO_SHARED=1 -fPIC";; esac
traps="-fsanitize=bounds,signed-integer-overflow,shift -fsanitize-trap=all"
for f in "$here"/src/*.c; do
    case $f in */audio_*) own=-w;; */color.c) own=-std=c11;; *) own="$traps -Wall -Wextra";; esac
    echo "$cc $flags $own -c $f -o $o/$(basename "$f").o"
done | xargs -P "${JOBS:-4}" -I{} sh -c '{}'
rm -f "$o/all.a"; $ar rcs "$o/all.a" "$o"/*.o # an archive, because some tests replace functions of the library
case $target in ios*|macos*) $cc -shared -s -o "$o/libsotto.dylib" "$o"/*.o -L"$ff/lib" -laeffmpeg -Wl,-install_name,@rpath/libsotto.dylib -Wl,-dead_strip && ls -l "$o/libsotto.dylib"; exit;; esac
link="-L$ff/lib -laeffmpeg -Wl,-rpath,\$ORIGIN -llog"
if [ -n "$FFWORK" ]; then
    echo 'int personality(unsigned long p) { (void)p; return 0; }' | $cc -x c -c - -o "$o/personality.o" && $ar rcs "$o/all.a" "$o/personality.o" # Android's C library stops without this call, which qemu-arm does not know
    b=$FFWORK/build-$target; link="-static -Wl,-z,muldefs $b/leave_out.o $b/libavformat/libavformat.a $b/libavcodec/libavcodec.a $b/libswresample/libswresample.a $b/libavutil/libavutil.a $FFWORK/opus-$target/lib/libopus.a"; fi
bad=0
for t in "$@"; do
    name=${t%%:*}; arguments=; case $t in *:*) arguments=${t#*:};; esac
    [ "$o/$name" -nt "$here/tests/$name.c" ] && [ "$o/$name" -nt "$o/sotto.c.o" ] || $cc $flags -w "$here/tests/$name.c" "$o/all.a" -o "$o/$name" $link -lm -ldl
    echo "== $target $t"
    if [ -n "$RUN" ]; then $RUN "$o/$name" $arguments || bad=1; continue; fi
    d=/data/local/tmp/sotto-$target; adb=${ADB:-adb}
    $adb shell "mkdir -p $d/tmp" && $adb push -q "$o/$name" "$ff/lib/$lib" $d/ > /dev/null
    $adb shell "cd $d && TMPDIR=$d/tmp ./$name $arguments" || bad=1
    $adb shell "rm -r $d"
done
exit $bad

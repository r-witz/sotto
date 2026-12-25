#!/bin/bash
# Compiles the library and runs every test of tests/ except those of the audio engine alone (tests/audio.sh): first with
# the address and undefined-behaviour sanitizers, then with the thread sanitizer.
# usage: tests/run.sh WORK [TEST...]
# TEST: a name such as "test_scan", or a name with arguments, such as "test_sotto daily". KINDS="asan tsan fast",
# JOBS=4.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); mkdir -p "$1"; work=$(cd "$1" && pwd); shift; . "$here/tests/compile.sh"
[ $# -gt 0 ] || { for t in "$here"/tests/test_*.c; do case $t in */test_audio_*) ;; *) set -- "$@" "$(basename "$t" .c)";; esac; done; }
bad=0
for kind in ${KINDS:-asan tsan}; do
    compile $kind
    for t in "$@"; do
        name=${t%% *}
        wrap=; [ $name != test_hold ] || wrap=-Wl,--wrap=so_lock,--wrap=so_unlock,--wrap=so_cond_wait,--wrap=pwrite,--wrap=fsync,--wrap=fdatasync,--wrap=rename
        [ $name != test_seen ] || wrap=-Wl,--wrap=so_now,--wrap=so_date
        [ $name != test_deaf ] || wrap="-Wl,--wrap=dlopen -rdynamic -fno-sanitize=function" # the test contains its own libpulse
        card=; [ $name != test_dop ] || for f in device dop player; do card="$card $o/card_$f.o"; $cc $flags -w -DAE_TEST -c "$here/src/audio_$f.c" -o "$o/card_$f.o"; done # with the hooks for a simulated card
        $cc $flags -w "$here/tests/$name.c" $card "$o/all.a" -o "$o/$name" $libs $wrap || { echo "== $kind $t: NOT BUILT"; bad=1; continue; }
        echo "== $kind $t"
        out=$work/$kind-${t//[ \/]/-}.txt # the whole output; only its end is printed here
        (cd "$here" && ASAN_OPTIONS=${ASAN_OPTIONS:-allocator_may_return_null=1} "$o/$name" ${t#"$name"} > "$out" 2>&1) || { echo "FAILED, see $out"; bad=1; }
        tail -20 "$out"
    done
done
python3 "$here/tools/gen_layout.py" --check || bad=1
[ $bad = 0 ] && echo "all passed" || echo "SOMETHING FAILED"
exit $bad

#!/bin/bash
# Runs one fuzzer of fuzz/ in two processes that share what they find: one with the address sanitizer, one with traps
# only, which is several times faster.
# usage: fuzz/run.sh NAME WORK SECONDS [KINDS]
# NAME: "sotto" for fuzz_sotto.c. The inputs in tests/crashes/NAME, which once made it fail, run first.
# New failures are left in WORK/NAME/crashes. KINDS="cover": runs the kept inputs once and prints which lines were
# reached.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); name=$1; mkdir -p "$2"; work=$(cd "$2" && pwd); seconds=$3; . "$here/tests/compile.sh"
run=$work/$name; mkdir -p "$run/corpus" "$run/crashes"; export TMPDIR=${TMPDIR:-/dev/shm} ASAN_OPTIONS=detect_leaks=${LEAKS:-0}:allocator_may_return_null=1
wrap=; case $name in sotto|sources) for f in so_now so_date malloc calloc realloc free write pwrite fsync fdatasync ftruncate rename realpath mkdir; do wrap="$wrap -Wl,--wrap=$f"; done;; esac
kept=$(ls "$here/tests/crashes/$name"/* 2> /dev/null || true)
for kind in ${4:-fuzz quick}; do
    compile $kind; $cc $flags -w -fsanitize=fuzzer "$here/fuzz/fuzz_$name.c" "$o/all.a" -o "$o/fuzz_$name" $libs $wrap
    [ -z "$kept" ] || LLVM_PROFILE_FILE=/dev/null "$o/fuzz_$name" $kept > "$run/$kind.log" 2>&1 || { tail -30 "$run/$kind.log"; exit 1; }
done
if [ "$4" = cover ]; then
    LLVM_PROFILE_FILE=$run/raw "$o/fuzz_$name" -runs=0 "$run/corpus" > /dev/null 2>&1 || true
    llvm-profdata merge -o "$run/data" "$run/raw"; llvm-cov report "$o/fuzz_$name" -instr-profile="$run/data" "$here"/src/*.c; exit
fi
for kind in ${4:-fuzz quick}; do
    "$work/$kind/fuzz_$name" -max_total_time="$seconds" -max_len=${LONGEST:-4096} -len_control=0 -timeout=30 -rss_limit_mb=3000 -reload=20 -artifact_prefix="$run/crashes/" "$run/corpus" > "$run/$kind.log" 2>&1 &
done
wait
for kind in ${4:-fuzz quick}; do grep -E "DONE|cov:" "$run/$kind.log" | tail -1; grep -E "ERROR|SUMMARY|runtime error|fuzz_$name.c:" "$run/$kind.log" | grep -v NEW_FUNC || true; done
[ -z "$(ls "$run/crashes")" ] || { ls "$run/crashes"; exit 1; }

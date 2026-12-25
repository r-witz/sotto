#!/bin/bash
# Runs all speed measurements of the audio engine, one after the other, on one core. Prints the clock rate of that core
# before each: a time is only valid when the core ran at full speed.
# usage: bench/audio.sh WORK_DIR FILE...
# FILE: a few minutes of music, one file of each format. "Bare" in the output is the FFmpeg of vendor/ffmpeg/out, called
# directly.
# CORE=2: which core. LOCK=file: waits for other measurements that hold this lock. Needs libsoxr and libswresample for
# the resamplers.
set -e
cd "$(dirname "$0")/.."; w=$(mkdir -p "$1" && realpath "$1"); shift
cat > "$w/clock.c" << 'X'
#include <stdio.h>
#include <time.h>
int main(void) { // a multiplication that waits for the one before takes 3 cycles
    struct timespec a, b; unsigned long x = 3;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (long i = 0; i < 200000000; i++) { x *= 5; __asm__("" : "+r"(x)); }
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("clock: %.2f GHz\n", 0.6 / ((double)(b.tv_sec - a.tv_sec) + 1e-9 * (double)(b.tv_nsec - a.tv_nsec)));
}
X
clang -O2 "$w/clock.c" -o "$w/clock"
tests/audio_cc.sh "$w/obj" "$w/decode" "-O2" bench/bench_audio_decode.c
tests/audio_cc.sh "$w/obj" "$w/loudness" "-O2" bench/bench_audio_loudness.c
tests/audio_cc.sh "$w/obj" "$w/resampler" "-O2" bench/bench_audio_resampler.c -lsoxr -lswresample -lavutil
on() { flock "${LOCK:-$w/lock}" taskset -c "${CORE:-2}" bash -c '"$0"; "$@"' "$w/clock" "$@"; }
on "$w/decode" 15 "$@"
on "$w/loudness" "$1"
on "$w/resampler" speed
"$w/clock"

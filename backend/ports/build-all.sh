#!/bin/bash
# Builds FFmpeg and the audio engine for every target this computer can build, and prints a table of their sizes.
# usage: NDK=<folder of the Android NDK> ports/build-all.sh [OUT_DIR]
# FFmpeg is built again only for targets older than tools/ffmpeg.sh or tools/target.sh (FRESH=1: always). It takes about a minute per target on eight cores.
cd "$(dirname "$0")/.." && out=${1:-zig-out}; bad=0; target=linux-x86_64; . tools/target.sh
size() { set -- "$1"/libae$2* "$1"/ae$2*; for f; do case $f in *.lib|*.a|*\**) ;; *) echo "$(wc -c < "$f" | tr -d ' ') | $(gzip -9 -c "$f" | wc -c | tr -d ' ')"; return;; esac; done; }
echo "| Target | libaeffmpeg, bytes | gzip | engine, bytes | gzip |"; echo "|---|---|---|---|---|"
for t in $targets; do
    case $t in ios-aarch64) [ "$(uname)" = Darwin ] || continue;; android*) [ -n "$NDK" ] || { echo "$t: no NDK"; bad=1; continue; };; esac
    log=$( { [ -z "$FRESH" ] && [ -d vendor/ffmpeg/out/$t ] && [ vendor/ffmpeg/out/$t -nt tools/ffmpeg.sh ] && [ vendor/ffmpeg/out/$t -nt tools/target.sh ] || tools/ffmpeg.sh $t; } 2>&1 && ports/build.sh $t "$out/$t" 2>&1) \
        || { echo "$t failed:"; echo "$log" | tail -5; bad=1; continue; }
    echo "| $t | $(size "$out/$t/lib" ffmpeg) | $(size "$out/$t/lib" .) |"
done
exit $bad

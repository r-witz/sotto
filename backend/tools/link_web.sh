#!/bin/bash
# Links a WebAssembly program that shares its memory with aeffmpeg.wasm and with the audio thread. bindings/web/SOUND.md explains each option.
# usage: tools/link_web.sh OUT.wasm OBJECTS AND LIBRARIES...
# Every input must be compiled for wasm32 with the processor features that tools/target.sh sets (cpu).
set -e
here=$(cd "$(dirname "$0")/.." && pwd); target=wasm32; . "$here/tools/target.sh"; out=$1; shift
imports=$out.imports; sed '/^#/d' "$here/vendor/ffmpeg/functions.txt" | tr -s ' ' '\n' | sed '/^$/d; s/^/aeff_/' > "$imports"; log=$out.log
link "$cc" "--no-stack-first --global-base=4194304 --allow-undefined-file=$imports" -mexec-model=reactor -s -o "$out" "$@" \
    -Wl,--import-memory,--import-table,--shared-memory,--initial-memory=16777216,--max-memory=1073741824,-z,stack-size=1048576,--gc-sections,--export=malloc,--export=free,--export=__stack_pointer > "$log" 2>&1 \
    || { grep error "$log"; exit 1; }
rm -f "$imports" "$log"

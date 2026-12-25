#!/bin/bash
# Compiles the audio engine with Clang and the given flags, then links a program against it. Zig is not used here
# because the sanitizers and libFuzzer come with Clang.
# usage: tests/audio_cc.sh OBJ_DIR OUT_FILE "FLAGS" SOURCE [LINK_FLAGS...]
# FF: a folder with include and lib of FFmpeg, or a build folder of tools/ffmpeg.sh with instrumented archives.
set -e
cc=${CC:-clang}; here=$(cd "$(dirname "$0")/.." && pwd); obj=$1; out=$2; flags=$3; main=$(realpath "$4"); shift 4
ff=${FF:-$here/vendor/ffmpeg/out/linux-x86_64}; mkdir -p "$obj"
if [ -d "$ff/lib" ]; then inc="-isystem $ff/include"; libs="-L$ff/lib -laeffmpeg -Wl,-rpath,$ff/lib"
else
    [ -d "$ff/h" ] || make -s -C "$ff" install-headers DESTDIR="$ff/h" > /dev/null
    inc="-DAE_FF_PLAIN -isystem $ff/h/usr/local/include"; libs="-Wl,--start-group $(ls "$ff"/lib*/lib*.a | tr '\n' ' ') -Wl,--end-group"
fi
inc="$inc -Wall -Wextra -Wno-unused-parameter"
# Exactly the audio files that build.zig lists; anything else in src is ignored.
for f in $(grep -o '"audio_[a-z_0-9]*\.c"' "$here/build.zig" | tr -d '"' | sort -u | sed "s|^|$here/src/|"); do
    o=$obj/$(basename "$f").o
    [ "$o" -nt "$f" ] && [ -z "$(find "$here/src" -name 'audio*.h' -newer "$o")" ] || echo "$cc -std=gnu11 $flags $inc $([ "$(basename "$f")" = audio_miniaudio.c ] && echo -w) -c $f -o $o"
done | xargs -P "${JOBS:-4}" -I{} sh -c '{}'
$cc -std=gnu11 $flags $inc -c "$main" -o "$obj/main.o"
$cc $flags "$obj"/*.c.o "$obj/main.o" -o "$out" "$@" $libs -lm ${LIBS--lpthread -ldl}
rm -f "$obj/main.o"

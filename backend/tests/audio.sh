#!/bin/bash
# Tests the audio engine (src/audio*) on its own, without the rest of the library. Makes no sound.
# usage: tests/audio.sh WORK_DIR
# Needs clang, python3 with numpy, the flac, lame, wavpack and ffmpeg commands, the development files of FFmpeg, and
# vendor/ffmpeg/out from tools/ffmpeg.sh.
# SANITIZE=1: runs everything again with the sanitizers. That takes a second build of FFmpeg.
set -e
cd "$(dirname "$0")/.."; w=$(mkdir -p "$1" && realpath "$1"); mkdir -p "$w/corpus"
zig build --prefix "$w/zig" --cache-dir "$w/zig-cache" # leaves nothing in the source tree
[ -f "$w/corpus/manifest.json" ] || python3 tests/audio_corpus.py "$w/corpus"
[ -f "$w/tones/soft.wav" ] || tests/audio_tones.sh "$w/tones"
f="-O1 -g -std=gnu11 "; l="$w/zig/lib/libsotto.a -L$w/zig/lib -laeffmpeg -Wl,-rpath,$w/zig/lib -lcurl -lm -ldl -lpthread"
clang $f -DAE_FF_LIBOPUS tests/test_audio_exact.c -o "$w/test_exact" $l -lavformat -lavcodec -lavutil # compares with the system's FFmpeg
for t in damage io clicks player life alsa; do clang $f tests/test_audio_$t.c -o "$w/test_$t" $l; done
tests/audio_cc.sh "$w/obj_dev" "$w/test_device" "-O1 -g -DAE_TEST" tests/test_audio_device.c; mkdir -p "$w/dop"
tests/audio_cc.sh "$w/obj_dev" "$w/test_dop" "-O1 -g -DAE_TEST" tests/test_audio_dop.c -rdynamic
clang -O1 -g -shared -fPIC tests/audio_fake_card.c -o "$w/fake_card.so"; tests/audio_cc.sh "$w/obj_dev" "$w/test_dop_faults" "-O1 -g -DAE_TEST" tests/test_audio_dop_faults.c
bad=0; run() { echo "== $1"; "$w/$@" || bad=1; }
# Runs inputs that once made a fuzzer fail through that fuzzer again. Prints details only when one of them fails.
again() { echo "== again: $1"; tests/audio_cc.sh "$w/obj_f$2" "$w/again_$1$2" "-O1 -g -DAE_FUZZ $3" fuzz/fuzz_audio_$1.c -fsanitize=fuzzer
    "$w/again_$1$2" tests/crashes/audio_$1/* > "$w/again.txt" 2>&1 && echo "$(ls tests/crashes/audio_$1 | wc -l) inputs" || { grep -a 'broken promise\|ERROR\|error:' "$w/again.txt"; bad=1; }; }
run test_alsa "$w/corpus/b.wav" "$w"; export ALSA_CONFIG_PATH="$w/asound.conf" # written by test_alsa: from here on ALSA knows no real card
run test_exact "$w/corpus"; run test_damage "$w/corpus"; run test_io "$w/corpus"; run test_clicks "$w/tones"; run test_device "$w/tones"; run test_life "$w/corpus"
out=$(mktemp -d "$w/out.XXXX"); run test_player "$w/corpus" "$out"; rm -r "$out"
run test_dop "$w/dop"; run test_dop_faults "$w/fake_card.so" "$w/dop"
for t in player source dop resample; do again $t ""; done
if [ -n "$SANITIZE" ]; then
    s=$w/ffmpeg; CC=clang SAN=address SAN_FLAGS=-fsanitize=undefined tools/ffmpeg.sh linux-x86_64 "$s"
    export LIBS="-L$s/opus-linux-x86_64-san/lib -lopus -lm -lpthread -ldl"
    FF=$s/build-linux-x86_64-san tests/audio_cc.sh "$w/obj_af" "$w/a_source" "-O1 -g -DAE_FUZZ -fsanitize=address,undefined -fno-sanitize-recover=undefined" \
        fuzz/fuzz_audio_source.c -fsanitize=fuzzer
    for t in damage io clicks player life; do FF=$s/build-linux-x86_64-san tests/audio_cc.sh "$w/obj_a" "$w/a_$t" "-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined" tests/test_audio_$t.c; done
    FF=$s/build-linux-x86_64-san tests/audio_cc.sh "$w/obj_ad" "$w/a_device" "-O1 -g -DAE_TEST -fsanitize=address,undefined -fno-sanitize-recover=undefined" tests/test_audio_device.c
    FF=$s/build-linux-x86_64-san tests/audio_cc.sh "$w/obj_ad" "$w/a_dop" "-O1 -g -DAE_TEST -fsanitize=address,undefined -fno-sanitize-recover=undefined" tests/test_audio_dop.c -rdynamic
    FF=$s/build-linux-x86_64-san tests/audio_cc.sh "$w/obj_ad" "$w/a_dop_faults" "-O1 -g -DAE_TEST -fsanitize=address,undefined -fno-sanitize-recover=undefined" tests/test_audio_dop_faults.c
    unset LIBS
    export TSAN_OPTIONS="suppressions=$PWD/tests/audio_tsan.txt"
    for t in player life; do tests/audio_cc.sh "$w/obj_t" "$w/t_$t" "-O1 -g -fsanitize=thread" tests/test_audio_$t.c; done; tests/audio_cc.sh "$w/obj_td" "$w/t_device" "-O1 -g -DAE_TEST -fsanitize=thread" tests/test_audio_device.c
    tests/audio_cc.sh "$w/obj_td" "$w/t_dop" "-O1 -g -DAE_TEST -fsanitize=thread" tests/test_audio_dop.c -rdynamic
    tests/audio_cc.sh "$w/obj_td" "$w/t_dop_faults" "-O1 -g -DAE_TEST -fsanitize=thread" tests/test_audio_dop_faults.c
    # Puts every file of the corpus through the checks of the fuzzer, whose settings are the last four bytes of an
    # input. Each file runs twice: with a known size, then as a stream.
    rm -rf "$w/all"; mkdir "$w/all"
    for f in "$w"/corpus/*.*; do for k in 0 4; do { cat "$f"; printf "\\1\\$k\\1\\100"; } > "$w/all/$k-$(basename "$f")"; done; done
    echo "== every file"; "$w/a_source" "$w"/all/* > "$w/again.txt" 2>&1 && grep -c '^Executed' "$w/again.txt" || { grep -a 'broken promise\|ERROR\|error:' "$w/again.txt"; bad=1; }
    run a_damage "$w/corpus"; run a_io "$w/corpus"; run a_clicks "$w/tones"; run a_device "$w/tones"; run t_device "$w/tones"; run a_life "$w/corpus"; run t_life "$w/corpus"
    run a_dop "$w/dop"; run t_dop "$w/dop"; run a_dop_faults "$w/fake_card.so" "$w/dop"; run t_dop_faults "$w/fake_card.so" "$w/dop"
    for t in a t; do out=$(mktemp -d "$w/out.XXXX"); run ${t}_player "$w/corpus" "$out"; rm -r "$out"; done
fi
exit $bad

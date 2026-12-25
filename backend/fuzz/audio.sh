#!/bin/bash
# Builds a fuzzer of the audio engine (fuzz_audio_*.c) and runs it for a while.
# usage: fuzz/audio.sh source|player|resample|dop CORPUS_DIR WORK_DIR [SECONDS] [FORMAT...]
#   source: audio files, one format after the other (SECONDS each). Each format has a corpus that grows from run to run
#   player: sequences of calls on ae_player, compared with a slow model
#   resample: reads in other sizes and orders, which must give the same samples
#   dop: the player with a card that is opened for DoP or PCM as it asks
# source needs an instrumented FFmpeg as well: CC=clang SAN=address SAN_FLAGS=-fsanitize=undefined,fuzzer-no-link
# tools/ffmpeg.sh linux-x86_64 DIR
# then FF=DIR/build-linux-x86_64-san and LIBS="-LDIR/opus-linux-x86_64-san/lib -lopus -lm -lpthread -ldl".
# CORPUS_DIR is made by tests/audio_corpus.py. Inputs that fail are left in WORK_DIR, with a line in WORK_DIR/log.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); what=$1; corpus=$(realpath "$2"); mkdir -p "$3"; work=$(realpath "$3"); secs=${4:-60}; shift 4 || shift $#
"$here/tests/audio_cc.sh" "$work/obj" "$work/fuzz_$what" "-O1 -g -DAE_FUZZ -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined" "$here/fuzz/fuzz_audio_$what.c" -fsanitize=fuzzer
cd "$work"
go() { ./fuzz_$what -max_total_time="$secs" -timeout=20 -rss_limit_mb=2048 -print_final_stats=1 -artifact_prefix="$work/$1-" "${@:2}" > "$work/$1.log" 2>&1 || echo "$1: failed" >> log
    echo "$1: $(grep -a -o 'number_of_executed_units:.*' "$1.log" | tr -s ' ') inputs, $(grep -a ' cov: ' "$1.log" | tail -1 | tr -s ' ' | cut -c1-90)" >> log; }
if [ $what != source ]; then mkdir -p $what; go $what -max_len=600 -len_control=0 $what $( [ -d "$here/tests/crashes/audio_$what" ] && echo "$here/tests/crashes/audio_$what" ); exit; fi
for f in "${@:-flac mp3 m4a aac opus ogg wav aiff wv mka webm mp4 caf dsf dff w64 au ape mpc tta ac3 eac3 dts wma ts tak shn thd}"; do for e in $f; do
    if [ ! -d "seeds/$e" ]; then
        mkdir -p "seeds/$e" "found/$e"
        for x in "$corpus"/*."$e" "$corpus"/../tones/*."$e" "$corpus"/more/*."$e"; do
            [ -f "$x" ] || continue
            # Small files run much faster. The padding of FLAC files is removed to leave room for music.
            cp "$x" "tmp.$e"; size=6000
            case $e in
                flac) metaflac --remove-all --dont-use-padding "tmp.$e";;
                ogg|opus|webm) size=10000;; # large pages
                ape|tak) size=60000;;       # large packets
                m4a|mp4) [ $(stat -c %s "$x") -le 13000 ] || { ffmpeg -v error -y -i "$x" -t 0.2 -c copy "tmp2.$e" && mv "tmp2.$e" "tmp.$e"; }; size=14000;; # the tables are at the end
            esac
            [ $(stat -c %s "$x") -gt 13000 ] || size=13000 # small enough to keep whole, with the tags behind the music
            for c in '\001\000\001\100' '\003\010\004\100'; do { head -c $size "tmp.$e"; printf "$c"; } > "seeds/$e/$(basename "$x")-${c:5:3}"; done
        done
    fi
    go "$e" -max_len=$(case $e in ape|tak) echo 70000;; *) echo 14000;; esac) "found/$e" "seeds/$e" "$here/tests/crashes/audio_source"
done; done

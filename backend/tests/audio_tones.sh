#!/bin/bash
# Makes the files for tests/test_audio_clicks.c, in every format that the ffmpeg command can write. tone.* is two
# seconds of a tone with whole periods, so that the file joins on to itself without a step; soft.* is the same with a
# fade at both ends.
# usage: tests/audio_tones.sh DIR
set -e
mkdir -p "$1"; cd "$1"
t='0.4*sin(2*PI*441*t)'
for r in 44100 48000; do
    ffmpeg -v error -y -f lavfi -i "aevalsrc=$t|$t:s=$r:d=2" -c:a pcm_f32le tone_$r.wav
    ffmpeg -v error -y -i tone_$r.wav -af "afade=in:d=0.05:curve=hsin,afade=out:st=1.95:d=0.05:curve=hsin" -c:a pcm_f32le soft_$r.wav
done
for k in tone soft; do
    e() { ffmpeg -v error -y -i ${k}_$1.wav "${@:3}" $k.$2; }
    e 44100 wav -c:a pcm_s16le; e 44100 aiff -c:a pcm_s24be; e 44100 caf -c:a pcm_s24le; e 44100 flac; e 44100 wv -c:a wavpack; e 44100 tta -c:a tta
    e 44100 mp3 -c:a libmp3lame -b:a 320k; e 44100 m4a -c:a aac -b:a 256k; e 44100 aac -c:a aac -b:a 256k; e 44100 ogg -c:a libvorbis -q:a 8; e 48000 opus -c:a libopus -b:a 256k
    e 48000 webm -c:a libopus -b:a 256k; e 44100 mka -c:a flac; e 48000 ac3 -c:a ac3 -b:a 640k; e 48000 eac3 -c:a eac3 -b:a 640k; e 48000 dts -c:a dca -strict -2 -b:a 1411k; e 44100 wma -c:a wmav2 -b:a 320k; e 44100 ts -c:a aac -b:a 256k
    ffmpeg -v error -y -i ${k}_44100.wav -c:a alac $k.alac.m4a
done
rm -f tone_*.wav soft_*.wav

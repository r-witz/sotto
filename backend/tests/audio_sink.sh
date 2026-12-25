#!/bin/bash
# Plays files into a silent sink of PulseAudio or PipeWire, records what arrives there and compares every sample. The
# default sink is not touched.
# usage: tests/audio_sink.sh WORK_DIR (after tests/audio.sh). Needs pactl, parecord, ffmpeg and python3 with numpy.
set -e
cd "$(dirname "$0")/.."; w=$(realpath "$1"); mkdir -p "$w/sink"; module=; rec=; bad=0
trap '[ -z "$rec" ] || kill "$rec" 2> /dev/null; [ -z "$module" ] || pactl unload-module "$module"' EXIT
tests/audio_cc.sh "$w/obj_play" "$w/play" "-O2 -g" tests/audio_play.c
system=$(pactl info | sed -n 's/^Default Sample Specification:.* \([0-9]*\)Hz$/\1/p') # the mixer converts all other rates, unless it may change its own
for rate in 44100 48000 96000 192000; do
    module=$(pactl load-module module-null-sink sink_name=ae_test sink_properties=device.description=ae_test rate=$rate format=s32le channels=2)
    sleep 0.5
    for bits in 16 24 32; do
        f=$w/sink/$rate-$bits.wav
        [ -f "$f" ] || ffmpeg -v error -f lavfi -i "anoisesrc=d=3:c=white:r=$rate:a=0.5,aformat=channel_layouts=stereo" -c:a pcm_s${bits}le "$f"
        pactl list short sinks | grep -q ae_test || exit 1 # without the silent sink the file would play aloud
        parecord --latency-msec=100 -d ae_test.monitor --raw --format=s32le --rate=$rate --channels=2 "$w/sink/got.raw" & rec=$!
        sleep 0.4
        said=$("$w/play" system ae_test "$f" | head -1)
        sleep 0.4; kill $rec; wait $rec 2> /dev/null || true; rec=
        python3 -I - "$f" "$w/sink/got.raw" $rate $bits "$said" "$system" << 'X' || bad=1
import sys, numpy as np
f, got, rate, bits, said = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
b = open(f, 'rb').read(); b = b[b.index(b'data') + 8:]
if bits == 24:
    x = np.frombuffer(b[:len(b) // 6 * 6], np.uint8).reshape(-1, 3).astype(np.int64); x = ((x[:, 0] | x[:, 1] << 8 | x[:, 2] << 16) << 40 >> 40) << 8
else: x = np.frombuffer(b[:len(b) // (bits // 4) * (bits // 4)], '<i%d' % (bits // 8)).astype(np.int64) << (32 - bits)
x = x.reshape(-1, 2); y = np.fromfile(got, '<i4').astype(np.int64); y = y[:len(y) // 2 * 2].reshape(-1, 2)
at = int(np.argmax((y != 0).any(1))) - int(np.argmax((x != 0).any(1)))
z = y[at:at + len(x)]; same = len(z) == len(x); worst = int(np.abs(z - x[:len(z)]).max()) if len(z) else -1
wrong = np.nonzero((z != x[:len(z)]).any(1))[0]; first = int(wrong[0]) if len(wrong) and worst > 128 else -1
rest = int(np.abs(y[at + len(x):]).max()) if len(y) > at + len(x) else 0
print('%d Hz, %d bits: %d frames, %d arrived, largest difference %d of 2^31, first wrong frame %d, behind the end %d. %s' % (rate, bits, len(x), len(z), worst, first, rest, said))
sys.exit(rate == int(sys.argv[6]) and not (same and worst <= (0 if bits < 32 else 128) and rest == 0))
X
    done
    pactl unload-module "$module"; module=; sleep 0.3
done
exit $bad

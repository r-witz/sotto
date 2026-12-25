#!/bin/bash
# Checks that music is really heard. Plays files with sotto-cli through a real PipeWire and its libpulse, records what
# comes out and looks for the tone. This finds what a simulated sound server misses, such as a sample rate that the real
# libpulse refuses.
# Linux only. The script starts a PipeWire of its own, without a session, a sound card or ALSA: the room stays silent,
# and the sound server of the desktop is not touched.
# usage: tests/heard.sh SOTTO_CLI WORK FILE...
# FILE: a steady tone (tools/dsd.py makes DSD, tests/audio_corpus.py makes tones). Needs python3 with numpy.
set -u
here=$(cd "$(dirname "$0")" && pwd); cli=$(realpath "$1"); mkdir -p "$2"; R=$(realpath "$2")/heard; shift 2
rm -rf "$R"; mkdir -p "$R/run" "$R/home" "$R/config" "$R/state"; chmod 700 "$R/run"
export XDG_RUNTIME_DIR=$R/run PIPEWIRE_RUNTIME_DIR=$R/run PULSE_RUNTIME_PATH=$R/run/pulse PULSE_SERVER=unix:$R/run/pulse/native HOME=$R/home XDG_CONFIG_HOME=$R/config XDG_STATE_HOME=$R/state
unset PIPEWIRE_REMOTE
printf 'pcm.!default { type null }\nctl.!default { type hw card 99 }\n' > "$R/asound.conf"; export ALSA_CONFIG_PATH=$R/asound.conf
mkdir -p "$R/config/pipewire/pipewire.conf.d"
echo 'context.objects = [ { factory = adapter args = { factory.name = support.null-audio-sink node.name = quiet media.class = Audio/Sink audio.position = [ FL FR ] audio.rate = 48000 monitor.channel-volumes = true } } ]' > "$R/config/pipewire/pipewire.conf.d/quiet.conf"
pipewire > "$R/pipewire.log" 2>&1 & a=$!; sleep 0.7
wireplumber -p policy > "$R/wireplumber.log" 2>&1 & b=$!
pipewire-pulse > "$R/pulse.log" 2>&1 & c=$!; sleep 1.5
trap 'kill $c $b $a 2> /dev/null; wait 2> /dev/null' EXIT
pactl set-default-sink quiet; sleep 0.3
[ "$(pactl list short sinks | grep -c .)" = 1 ] && pactl list short sinks | grep -q quiet || { echo "not alone with our own output: stopped"; exit 1; }
bad=0; n=0
for f in "$@"; do
    n=$((n + 1)); d=$R/$n; mkdir -p "$d/music"; cp "$f" "$d/music/"
    parecord --latency-msec=50 -d quiet.monitor --raw --format=float32le --rate=48000 --channels=2 "$d/got.raw" & r=$!; sleep 0.3
    (sleep 1.8; pactl list sink-inputs | grep -i 'channel map' > "$d/map") & m=$!
    printf 'files\nfolder %s\nwait\nplay all\nsleep 2\npath\nquit\n' "$d/music" | timeout 25 "$cli" --data "$d/data" > "$d/said.txt" 2>&1
    kill $r; wait $r $m 2> /dev/null
    if grep -qE 'of-center|aux' "$d/map"; then echo "WRONG    $(basename "$f") goes out as $(cut -d: -f2 "$d/map")"; bad=$((bad + 1)); continue; fi # left and right went out as other channels
    python3 -I - "$d/got.raw" "$(basename "$f")" "$(grep -a -- '->' "$d/said.txt" | tail -1)" << 'X' || bad=$((bad + 1))
import sys, numpy as np
x = np.fromfile(sys.argv[1], '<f4'); x = x[:len(x) // 2 * 2].reshape(-1, 2).max(axis=1)
i = np.nonzero(np.abs(x) > 1e-3)[0]
if len(i) < 1000: print('SILENCE  %-34s %s' % (sys.argv[2], sys.argv[3])); sys.exit(1)
y = x[i[0]:i[-1] + 1]; m = y[len(y) // 4:len(y) // 4 * 3]; f = np.abs(np.fft.rfft(m * np.hanning(len(m)))); f[:3] = 0
hole = int(np.diff(i).max()); print('%s %-34s %.2f s, %.0f Hz, longest hole %.1f ms   %s' % ('heard   ' if hole < 480 else 'HOLES   ', sys.argv[2], len(y) / 48000, f.argmax() * 48000 / len(m), hole / 48, sys.argv[3]))
sys.exit(hole >= 480)
X
    rm -rf "$d/got.raw" "$d/data" "$d/music"
done
# Restarts the sound server while the first file plays, as a system update does. "play" must bring the music back
# without a restart of the app.
d=$R/again; mkdir -p "$d/music"; cp "$1" "$d/music/"
(sleep 2.5; kill $c; sleep 1; exec pipewire-pulse > "$R/pulse2.log" 2>&1) & e=$!
(printf 'files\nfolder %s\nwait\nplay all\n' "$d/music"; sleep 7; pactl set-default-sink quiet; echo pause; sleep 2; echo quit) | timeout 25 "$cli" --data "$d/data" > "$d/said.txt" 2>&1 & p=$!
sleep 6.5; parecord --latency-msec=50 -d quiet.monitor --raw --format=float32le --rate=48000 --channels=2 "$d/got.raw" & r=$!
wait $p; kill $r; c=$e
python3 -I -c 'import sys, numpy as np; x = np.fromfile(sys.argv[1], "<f4"); n = int((np.abs(x) > 1e-3).sum()); print("after a restart of the sound server:", "heard" if n > 20000 else "SILENCE"); sys.exit(n <= 20000)' "$d/got.raw" || bad=$((bad + 1))
echo "heard: $n files, $bad failures"; [ $bad = 0 ]

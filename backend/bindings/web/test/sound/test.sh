#!/bin/bash
# Tests the sound of the web binding in real browsers, silently: decodes every file of the corpus, plays music, and plays in a hidden tab.
#
# usage: bindings/web/test/sound/test.sh WORK [BROWSER...]
#   WORK           the folder that was given to tests/audio.sh, which made the corpus there
#
# environment:
#   PULSE_SERVER   a PulseAudio without a sound card, so that nothing can be heard. Chromium and WebKit do not play without a sound server. To start one:
#                  pulseaudio -n -L 'module-null-sink rate=48000' -L 'module-native-protocol-unix auth-anonymous=1 socket=SOCKET'
#   PLAYWRIGHT     the folder where "npm install playwright" was run (default: the current one)
#   CHROMIUM       the program for the hidden tab (default: that of Playwright)
#   MORE           a folder with more files to decode
set -e
cd "$(dirname "$0")/../../../.."; w=$(cd "$1" && pwd); shift; t=$w/web; mkdir -p "$t/files" "$t/native" "$t/run"
case $PULSE_SERVER in unix:*) ;; *) echo "set PULSE_SERVER to a silent sound server, see the top of $0"; exit 2;; esac
[ "$(pactl --server "$PULSE_SERVER" list short sinks 2> /dev/null | grep -vc module-null-sink)" = 0 ] || { echo "$PULSE_SERVER has a real sound card"; exit 2; }
ports/build.sh wasm32 "$t/out"; ln -sfn out/lib/ae.wasm "$t/ae.wasm"
noise() { # NAME RATE SECONDS SEED OPTIONS...
    local f=$t/files/$1.flac n="anoisesrc=d=$3:c=pink:r=$2:a=0.3:seed=$4" m="anoisesrc=d=$3:c=pink:r=$2:a=0.3:seed=$(($4 + 1))"; shift 4
    [ -f "$f" ] || ffmpeg -v error -f lavfi -i "$n" -f lavfi -i "$m" -filter_complex "amerge=2${hole}" "$@" "$f"
}
noise a 44100 4 1 -sample_fmt s16; noise b 96000 3 3 -sample_fmt s32 -bits_per_raw_sample 24; noise d 48000 12 7 -sample_fmt s16
hole=",volume=0:enable='between(t,20,40)'" noise c 44100 50 5 -sample_fmt s16
ln -sf "$w"/corpus/* ${MORE:+"$MORE"/*} "$t/files/"
(unset CC LIBS FF; tests/audio_cc.sh "$w/obj_s" "$w/samples.host" "-O2 -ffp-contract=off -fno-math-errno -w" ports/samples.c)
"$w/samples.host" write "$t/native" "$t"/files/*
bad=0; node bindings/web/test/sound/run.mjs "$t" "$@" || bad=1
case " ${*:-chromium} " in *" chromium "*)
    export CHROMIUM=${CHROMIUM:-$(cd "${PLAYWRIGHT:-.}" && node -p 'require("playwright").chromium.executablePath()')}; node bindings/web/test/sound/hidden.mjs "$t" || bad=1;;
esac
exit $bad

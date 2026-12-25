#!/bin/bash
# Compares the speed of two builds of FFmpeg when they open, seek in and decode the same files.
#
# usage: ports/speed.sh OLD NEW WORK_DIR FILE...
#   OLD, NEW   folders with lib/ and include/, such as vendor/ffmpeg/out/TARGET
#   RUNS       runs in each of the five turns (default 3)
#   CPU        the core to run on (default 2)
#
# The builds take turns. For instructions, cycles and time it prints new divided by old, each from the cheapest run, and warns if the samples differ.
# On a busy machine the time means nothing: trust the instructions, and the cycles with care.
set -e; cd "$(dirname "$0")/.."; here=$PWD; old=$(realpath "$1") new=$(realpath "$2"); mkdir -p "$3"; work=$(realpath "$3"); shift 3
flags="-O2 -ffp-contract=off -fno-math-errno"
FF=$old "$here/tests/audio_cc.sh" "$work/obj-old" "$work/speed.old" "$flags" ports/speed.c
FF=$new "$here/tests/audio_cc.sh" "$work/obj-new" "$work/speed.new" "$flags" ports/speed.c
one() { taskset -c "${CPU:-2}" "$work/speed.$1" "$2" "${RUNS:-3}" "$3" || true; }
printf '%-34s %7s %7s %7s\n' "new/old" instr. cycles time
for f; do for what in open seek decode; do
    for turn in 1 2 3 4 5; do echo "old $(one old $what "$f")"; echo "new $(one new $what "$f")"; done |
    awk -v name="$what $(basename "$f")" '{ h[$1] = $2 " " $3; for (i = 4; i <= 6; i++) if (!(($1, i) in b) || $i < b[$1, i]) b[$1, i] = $i }
        END { printf "%-34s", name; for (i = 4; i <= 6; i++) if (b["old", i]) printf " %7.3f", b["new", i] / b["old", i]; else printf " %7s", "-"
              print "  " b["old", 6] " -> " b["new", 6] " us " (h["old"] == h["new"] ? "" : "  OTHER SAMPLES") }'
done; done

# The audio engine on every platform

Scripts that build and test the audio engine (`src/audio*`) alone, without the rest of Sotto. To build all of Sotto, see
[Building](../docs/building.md).

```sh
ports/build.sh linux-aarch64      # one target, into zig-out/linux-aarch64
```

The result is `include/audio.h`, the static library `libae.a`, the shared library, and the `libaeffmpeg` that both need. For
`wasm32` there is `ae.wasm` instead of the shared library: see [Sound in a web page](../bindings/web/SOUND.md).

## Building

| Command | What it does |
|---|---|
| `ports/build.sh TARGET [OUT_DIR]` | builds one target, and FFmpeg too if it is missing |
| `ports/build-all.sh [OUT_DIR]` | builds every target that this computer can build, and prints the table of sizes below |
| `ports/apple/build.sh` | on a Mac: libraries for Macs, and xcframeworks for iPhones and their simulator |

Zig 0.17.1 compiles all targets, with two exceptions:

- **Android** uses the compiler of the NDK, because Zig compiles 32-bit ARM there without floating point. Set `NDK` to its
  folder.
- **Apple** targets are complete only on a Mac. Other computers build macOS and the iOS simulator without a sound card,
  because only Apple distributes the headers for it. They cannot build for iPhones at all.

## Sizes

In bytes, as published. "gzip" is `gzip -9`.

| Target | libaeffmpeg, bytes | gzip | engine, bytes | gzip |
|---|---|---|---|---|
| linux-x86_64 | 1,932,416 | 1,041,660 | 290,464 | 147,410 |
| linux-aarch64 | 1,650,032 | 984,953 | 223,520 | 119,144 |
| android-arm64 | 1,590,072 | 987,114 | 214,976 | 114,805 |
| android-armv7 | 1,650,232 | 995,126 | 237,612 | 130,296 |
| android-x86_64 | 1,861,216 | 1,035,585 | 256,680 | 129,335 |
| windows-x86_64 | 2,082,304 | 1,139,419 | 332,800 | 170,691 |
| macos-aarch64 (no sound card) | 1,820,656 | 1,028,940 | 236,872 | 104,285 |
| macos-x86_64 (no sound card) | 2,086,432 | 1,092,446 | 248,736 | 126,668 |
| ios-sim-aarch64 (no sound card) | 1,787,552 | 1,014,798 | 236,984 | 103,376 |
| wasm32 | 1,935,345 | 990,204 | 148,874 | 62,902 |

## Testing

```sh
tests/audio.sh WORK                                          # makes the test files; see docs/testing.md
RUN="qemu-aarch64 -L ROOT" ports/test.sh linux-aarch64 WORK  # runs the tests of the engine on another target
```

On Android the tests run on the device or emulator that `adb` finds. `ports/speed.sh OLD NEW WORK FILE...` compares the
speed of two builds of FFmpeg.

The tests decode the whole corpus of 388 files and compare the samples with those of `linux-x86_64`. Twelve of the files are
invalid and must be refused. Lossless files are equal on every target. Lossy files can differ by rounding, by at most
8.3e-7.

| Target | Where it ran | Which tests |
|---|---|---|
| `linux-x86_64` | Linux | all |
| `linux-aarch64` | qemu | all but the damaged files |
| `android-x86_64` | emulator, Android 17 | all. The device test ran with an earlier build |
| `android-arm64` | qemu, and translated in the emulator | all |
| `android-armv7` | qemu | all |
| `windows-x86_64` | Wine | samples and clicks. The other tests use calls that Windows does not have |
| `wasm32` | Chromium, Firefox and WebKit | see [Sound in a web page](../bindings/web/SOUND.md#testing) |
| macOS, iOS simulator | never run | none |

`test_audio_life` reports one or two failures on ARM under qemu and in the emulator. It checks that rendering never gives up
the processor, but the translator does that itself when it meets new code.

**Never tested on real hardware:**

- a phone, a tablet, a Mac or a Windows computer
- the low-latency, exclusive and memory-mapped modes of AAudio, which the emulator does not have
- the sound card of macOS, iOS and Windows
- `ports/apple/build.sh`, which has only run on Linux, with stand-ins for Apple's tools

## Android and AAudio

The engine plays through AAudio, which every Android since 8.0 has. OpenSL is left out. In the emulator, tracks of 44.1, 48
and 96 kHz were each opened at their own rate, and the music went on by itself after the sound server had been killed.

miniaudio does not cover all of AAudio:

- it cannot list the output devices;
- it sets a buffer size only when the program allows that;
- it can ask for low latency, but not for saving power, so the engine sets that itself;
- when a device disappears, it opens another one on a thread of its own.

## What is left out of FFmpeg

`libaeffmpeg` has every demuxer, parser and decoder that is listed in `tools/ffmpeg.sh`. To make it small, these parts are
missing:

- messages, the help texts of options, and descriptions of codecs that are not for sound (`tools/ffmpeg.sh`);
- functions that only pictures, video, encoders, encryption or text options would use (`tools/leave_out.c`, with the reason
  for each);
- unwind tables, and tables that can be computed at the start, except where that made FLAC, MP3, AAC or MLP slower.

A full build and the small one gave the same samples for 70 files of all formats and for 15,400 damaged copies of them.
FLAC, MP3, AAC and Opus are as fast as before. Speex, DTS and AMR are slower, which saves 74 KB on `android-arm64`: see
[Measurements](../docs/measurements.md).

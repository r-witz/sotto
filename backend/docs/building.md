# Building

Sotto is built with [Zig](https://ziglang.org) 0.17.1, which brings a C compiler and the C libraries for most
platforms. You also need `make`, `perl`, `curl` and Bash.

## 1. FFmpeg, once for each platform

```sh
tools/ffmpeg.sh linux-x86_64
```

This downloads the source of FFmpeg and Opus, checks their SHA-256, and builds a small library named
`libaeffmpeg` with only what reading and decoding music needs. The result goes to `vendor/ffmpeg/out`. The
downloads and object files stay in `.ffmpeg-build`, which you can delete.

The targets are `linux-x86_64`, `linux-aarch64`, `android-arm64`, `android-armv7`, `android-x86_64`,
`windows-x86_64`, `macos-aarch64`, `macos-x86_64`, `ios-aarch64` (only on a Mac), `ios-sim-aarch64`,
`ios-sim-x86_64` and `wasm32`.
For Android, set `NDK` to the folder of the Android NDK.

## 2. Sotto

| Command | Result |
|---|---|
| `zig build` | for this computer: `zig-out/lib`, `include` and `bin/sotto-cli` |
| `zig build -Dtarget=aarch64-linux-gnu` | Linux on ARM |
| `zig build -Dtarget=aarch64-linux-android.29 -Dndk=FOLDER` | Android; also `x86_64-linux-android.29` and `arm-linux-androideabi.29` |
| `zig build -Dtarget=x86_64-windows-gnu` | `sotto.dll` and its import library |
| `zig build -Dtarget=aarch64-macos.11.0` | macOS; without sound unless you build on a Mac |
| `zig build wasm` | `zig-out/wasm32`: `sotto.wasm` and `aeffmpeg.wasm` for a web page |
| `zig build symbols` | the shared library with debug information. Keep it for each release, to read crash reports |
| `zig build check` | compiles every file for every platform, without linking |

`libsotto` needs `libaeffmpeg` beside it. Keep the two apart: the licence of FFmpeg asks for it
([details](audio.md#licences)).

| Option | Meaning |
|---|---|
| `-Doptimize=small` | a smaller library |
| `-Dhttp=false` | leaves out the requests of the library itself; servers then need `sotto_host.http` |
| `-Dffmpeg=FOLDER` | another build of `libaeffmpeg` |

On Android, iOS and the web, the app makes the requests to servers itself, through `sotto_host.http`. The Dart and web
bindings do that for you.

## Releases

```sh
tests/release.sh WORK_FOLDER
```

builds every platform twice, from two different folders. It checks that both builds have the same bytes, and that
no file contains the name of a folder or user of the computer it was built on.

# Testing

All tests are silent. They use temporary folders and never touch your music. `WORK` is a folder for build
output; it can be reused.

| Command | What it does |
|---|---|
| `tests/run.sh WORK` | all tests but those of the sound, with address and undefined-behaviour checks, then with the thread checker |
| `KINDS=fast tests/run.sh WORK test_scan` | one test, compiled as it is released |
| `tests/audio.sh WORK` | the sound: every format sample by sample, damaged files, clicks, outputs, DSD. `SANITIZE=1` adds the checkers |
| `tests/heard.sh CLI WORK FILE...` | plays files through a private PipeWire server and checks that the tone arrives. Linux only |
| `tests/port.sh TARGET WORK` | the tests on another processor or system |
| `node tests/web.mjs WASM WORK` | the web build, without a browser |
| `tests/release.sh WORK` | see [Building](building.md#releases) |

You need clang. `tests/audio.sh` and `tests/web.mjs` also need the `ffmpeg` program to make their music, and
`tests/heard.sh` needs PipeWire and Python with NumPy. `tests/audio.sh` downloads two small Musepack files once, because no
free program can make them. The bindings have tests of their own, described in their
READMEs.

`test_hold` measures how long the library lock is held, so it can fail on a busy computer.

## What was run where

| Platform | Tests |
|---|---|
| Linux x86-64 | everything, with all checkers and fuzzers; 57 files of every format heard through PipeWire |
| Android x86-64 | the tests of the whole library, in the emulator |
| Android arm64 and armv7 | most of the same, in qemu |
| Windows x86-64 | `sotto-cli`, `tests/windows_files.c`, `tests/windows_http.c`, and Navidrome and Jellyfin as sources, in Wine. Not seen there: the error for a certificate that is not trusted |
| Web | `tests/web.mjs` in Node; `bindings/web/test` in Chromium, Firefox and WebKit |
| macOS, iOS | compiled and linked, never run |

Never tried: a phone, a Mac, a Windows computer, a real converter for DSD, a real Plex server, and a library on a
network drive.

## Fuzzing

```sh
fuzz/run.sh library WORK 600             # fuzz_library.c for ten minutes
fuzz/audio.sh source CORPUS WORK         # the fuzzers of the sound; see the file
```

There are three kinds of fuzzers:

1. **Bytes from outside**: music files, tags, pictures, lyrics, JSON, server answers and Sotto's own files.
2. **Sequences of calls**: the input is read as a list of calls. They run against the real module and against a
   simple, slow model, and the answers must agree. This covers the queue, player, library, search, cache and
   store, and all of `sotto.h` with a disk, a network and a memory that fail.
3. **Old against new**: two versions of a function must give the same result.

Every input that ever found a bug is kept in `tests/crashes` and runs again before each fuzzing session. Many of
them also run with the normal tests.

## Benchmarks

`bench/bench_*.c` measure one module each; the first lines of each file say how to build and run it. The results are
in [Measurements](measurements.md).

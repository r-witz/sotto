# Sound in a web page

How the audio engine runs in a browser, and how to use it in a program of your own. If you use `sotto.js`, you need only the
part about [the two headers](#with-and-without-isolation).

```
page                     Worker                               audio thread (AudioWorklet)
page.js                  output.js                            worklet.js
AudioContext, clicks,    your program and aeffmpeg.wasm:      a second instance of your program in the
output device            decodes ahead, decides everything    same memory, which only renders
```

## Using the engine alone

```sh
ports/build.sh wasm32 OUT_DIR
```

This needs only Zig, and writes to `OUT_DIR/lib`:

| File | Content |
|---|---|
| `ae.wasm` | the engine with simple functions for JavaScript (`test/sound/engine.c`) |
| `aeffmpeg.wasm` | FFmpeg |
| `libae.a` | the engine, for linking into your own program |

```js
// page
const worker = new Worker('worker.js', { type: 'module' });
const sound = new SoundPage(worker, { onstate: (state) => {} });   // 'running', 'stopped' or 'blocked'

// worker.js
self.onmessage = async ({ data }) => {
  if (!data.sound) return;
  const program = await load({ program: 'ae.wasm', ffmpeg: 'aeffmpeg.wasm', imports: (memory) => ({ ae: { read, close } }) });
  const player = new Player(data.sound, program);
};
```

`test/sound/worker.js` is a complete example. `read` must return at once. In a Worker it can read a file of the private
storage, make a synchronous request, or copy bytes that are already in memory.

| Module | Runs in | Task |
|---|---|---|
| `page.js` | page | `SoundPage`: the `AudioContext`, the first click, the output device |
| `load.js`, `wasi.js` | Worker | put both modules into one memory; clock, random numbers and messages for C |
| `output.js` | Worker | `Output`: passes sound to the audio thread, for any program with a render function |
| `test/sound/player.js` | Worker | `Player`: an `ae_player` with an `Output`, for `ae.wasm` |
| `worklet.js` | audio thread | loaded by `page.js`, so it must stay a file of its own |
| `clock.js` | page and Worker | one clock for both, which does not follow the time of day |

## With and without isolation

Threads can share memory only when these headers are sent with the page, the file of the Worker, and everything else that
the page loads from the same place:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

| | With the headers | Without them |
|---|---|---|
| How the sound arrives | the audio thread renders from shared memory | the Worker sends blocks |
| Pausing and volume | at once, apart from the delay of the browser | about 0.3 s later |
| A busy page or Worker | no gap while decoded music is left | a gap if the Worker is busy for more than about 0.3 s |
| Pictures from other sites | need CORS or `Cross-Origin-Resource-Policy` | no restriction |

`crossOriginIsolated` decides which way is used. There is nothing to configure.

## Linking your own program

```sh
target=wasm32; . tools/target.sh          # $cc is now the compiler with the right options
$cc -DAE_NO_THREADS -DAE_NO_FILES -Iinclude -c yours.c -o yours.o
tools/link_web.sh yours.wasm yours.o OUT_DIR/lib/libae.a
```

Your program and FFmpeg share one memory and one table of functions, so use `tools/link_web.sh` to link. Every object must
be compiled with the processor features of `tools/target.sh`, above all atomics and bulk memory. The linker refuses others.

| Option of the linker | Reason |
|---|---|
| `--import-memory`, `--shared-memory`, 16 MB at first, 1 GB at most | `load.js` creates the memory, and both numbers must match it |
| `--global-base=4194304`, `--no-stack-first` | the first 4 MB hold the data and the stack of `aeffmpeg.wasm` |
| `--import-table` | the modules pass functions to each other by their index in the table. FFmpeg has the low indices |
| `--export=malloc`, `--export=free` | for JavaScript |
| `--export=__stack_pointer` | the audio thread gets a stack of its own |
| `--allow-undefined-file` | the functions of `vendor/ffmpeg/functions.txt`, with the prefix `aeff_`, come from the other module |

Rules for your code:

- Each module has its own allocator. Free memory of `aeff_av_malloc` only with `aeff_av_free`.
- On the audio thread, every function that needs JavaScript or the system throws, except the clock. Do not call `malloc`
  there, and do not wait for a lock.
- You can replace single functions of `wasi_snapshot_preview1` with the `imports` of `load()`. `wasi.js` has the clock, random
  numbers and messages, and answers "not supported" to the rest, files among them.

## FFmpeg and the LGPL

The page loads `aeffmpeg.wasm` at run time, like a shared library elsewhere. Anyone can build a changed version with
`tools/ffmpeg.sh wasm32` and put it in its place. To keep that possible:

- do not link it into your program, and do not embed it in the JavaScript;
- keep its name;
- offer its source, as [docs/audio.md](../../docs/audio.md#licences) describes.

## Testing

```sh
bindings/web/test/sound/test.sh WORK      # its first lines explain what it needs
```

It runs silently in Chromium, Firefox and WebKit (the engine of Safari, here on Linux), and checks:

- **Decoding:** every file of the corpus, compared with the native library. Lossless files are equal, and others differ by at
  most 1.5e-4.
- **Playing, with and without the headers:** two tracks with different rates arrive sample for sample and without a gap,
  while the Worker and the page are blocked. Position, pause, seek and the first click are checked too.
- **A hidden tab, in Chromium only:** the music goes on through 20 s of silence and a change of the rate.

**Not tested:** Safari itself, phones, browsers on Windows and macOS, a real sound card, the stronger throttling of Chromium
after five minutes, and pages that Android or iOS suspends.

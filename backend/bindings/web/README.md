# Sotto for the web

Sotto as WebAssembly in a Worker, with a small layer of ES modules around it. No bundler, no dependencies.

```js
import { Kind, Sort, Sotto, pick } from './sotto.js';

const sotto = await Sotto.open();
button.onclick = async () => {
  const folder = await pick();
  if (folder) await sotto.addFolder(folder);
};
sotto.on('library', async () => {
  const albums = await sotto.list(Kind.ALBUM, { sort: Sort.NAME });
  albums.onrows = draw;                          // rows arrive in blocks; until then row(i) is undefined
  console.log(albums.count, albums.row(0)?.title);
});
```

`sotto.d.ts` lists every function, and `include/sotto.h` explains them. `example/` is a plain page with a list, a player,
folders and servers.

## Building

From the root of the project:

```sh
tools/ffmpeg.sh wasm32                    # once
zig build wasm                            # zig-out/wasm32: sotto.wasm and aeffmpeg.wasm
python3 -m http.server                    # then open http://localhost:8000/bindings/web/example/
node bindings/web/deploy.mjs FOLDER       # copies everything a page needs, with a compressed .br file for each
```

## Serving the files

- **HTTPS or localhost.** Elsewhere browsers have no private storage, and `open` rejects with `NOT_ALLOWED` after
  2 seconds.
- **`application/wasm`** is the type for `.wasm` files.
- **Two headers are recommended**: `Cross-Origin-Opener-Policy: same-origin` and
  `Cross-Origin-Embedder-Policy: require-corp`. With them, the audio thread makes the sound itself. Without them, the
  Worker sends it in blocks of 40 ms, and pausing reacts a little later. Everything else is the same.
  [SOUND.md](SOUND.md) has the details.

## Using it

**Storage**

- Only one tab can have the library open. A second one gets `Problem.IN_USE`.
- Changes are written within 300 ms. A tab that is killed loses no more than that.
- A browser may delete everything a page has stored when the disk is nearly full. `addFolder` and `signIn` ask it not to.
  `sotto.persisted` and the event `persisted` have the answer. If it is no, tell the user, and call `persist()` again later.
- When the storage fails while opening, `open` tries for 2 seconds and then rejects. It never opens an empty library because
  of an error.
- When the user leaves the page with the library open and comes back, the page is loaded again.

**Folders**

- Only Chromium remembers a folder. After a reload its state can be `waits`: call `allowFolder` from a click.
- In other browsers the state is `choose`, and the user has to choose the folder again. Its tracks, likes and playlists are
  still there. So an empty list does not always mean "no music".
- A file that was changed, renamed or deleted after the folder was chosen reports a problem when it is played. Choose the folder
  again to read the changes. In Chromium, a reload is enough.

**Covers**

- A cover keeps its id when its picture changes. If you store covers, drop them at the event `covers` (id 0 means all).
- Pass an `AbortSignal` to `cover(id, side, { signal })`, and abort it when the row is scrolled away. With a slow server,
  hundreds of old requests would otherwise wait in line.

**Sound and servers**

- Browsers play no sound before a click or a key. Until then `sotto.output` is `blocked`.
- `showPlaying(sotto)` puts the title and the cover into the media panel of the browser and the system, and makes the media
  keys work. It plays a silent sound beside the music, because browsers show nothing for an `AudioContext` alone.
- A server must allow the page to read its answers (CORS), as Navidrome does. Otherwise the problem is `NO_CONNECTION`,
  because the browser does not tell the reason.

After `close`, every call rejects with an error, including those that were still waiting for an answer.

## Testing

```sh
node test/names.mjs                             # constants, fields and functions, compared with sotto.h
node test/disk.mjs SECONDS                      # the file system: power cuts, killed tabs, full disks
node test/music.mjs WORK/many 20000             # makes the music for the next test; needs ffmpeg
node test/run.mjs WORK ../../zig-out/wasm32     # everything, in Chromium, Firefox and WebKit
```

`test/run.mjs` needs Playwright and a silent sound server; its first lines explain the options. `test/types.ts` checks the
TypeScript types.

## Known limits

- Tested in Chromium, Firefox and WebKit on Linux. Never tested in Safari itself, on a phone, or on Windows and macOS.
- On Linux, Chromium leaves out files and folders of a remembered or dropped folder whose name contains
  `: ? " * < > | \`, begins with a space or `~`, or, for folders, ends with a dot or a space. It reports nothing, so the music
  in them is missing: 7,581 of 110,000 files in our test library. So tell the user, and offer the other way: `pick(true)`
  leaves nothing out, but the folder is not remembered. More in [Known limits](../../docs/limits.md).
- DSD is always converted to PCM. `setDsd` with `Dsd.DOP` rejects with `NOT_SUPPORTED`.
- Tokens of servers are in the private storage of the page, where every script of the same site can read them. A browser has
  no better place.

## Files

| File | Runs in | Task |
|---|---|---|
| `sotto.js`, `names.js`, `folders.js` | page | the API, the constants of `sotto.h`, choosing folders |
| `page.js` | page | the `AudioContext` |
| `session.js` | page | the media panel and the media keys |
| `worker.js` | Worker | runs the library in small steps and answers the page |
| `load.js`, `wasi.js`, `native.js` | Worker | load the modules, give them a clock, call C functions |
| `files.js`, `disk.js` | Worker | chosen folders, and a small file system in the private storage |
| `http.js` | Worker | requests and tokens |
| `output.js` | Worker | passes the sound to the audio thread |
| `worklet.js` | audio thread | plays it |
| `clock.js` | page and Worker | one clock for all threads |

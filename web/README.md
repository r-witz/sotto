# Sotto for the web

The music player as a web app: Svelte 5 and Vite over the backend's WebAssembly binding. No server of its own: everything stays in the browser.

## Build

Node 24 or newer, and the backend's two WebAssembly files (`zig build wasm` in `../backend`).

```sh
npm install
npm run dev       # a server that reloads while you work
npm run check     # types and accessibility; warnings are errors
npm run build     # dist/, with a compressed .br file beside each file
npm run serve     # serves dist/ at http://localhost:4173/
```

`SOTTO_WASM` names another folder with `sotto.wasm` and `aeffmpeg.wasm`.

## Test

```sh
npx playwright install    # once: Chromium, Firefox and WebKit
npm run build
npm test                  # needs ffmpeg the first time, to make 200 albums of short tones
```

The browsers run without windows. Chromium and Firefox are muted; WebKit cannot be, so give it a silent sound server with `PULSE_SERVER`.
`tests/build.spec.ts` looks at the built files. It fails when the app's own JavaScript reaches 50 KB compressed, when `backdrop-filter` is lost, or when a
file tells who built it.

## Release

Put `dist/` on any server for static files that

- uses **HTTPS** (browsers give other pages no private storage),
- sends **`Cross-Origin-Opener-Policy: same-origin`** and **`Cross-Origin-Embedder-Policy: require-corp`** with every file, so that the audio thread can make
  the sound itself,
- answers addresses without a file, such as `/album/12`, with `index.html`,
- knows `application/wasm`, and sends the `.br` files to browsers that accept them.

Files in `assets/` have their contents in their name and may be cached forever; all others must not be. `tools/serve.ts` does all of this in 50 lines.

## Where things are

| Folder | What |
|---|---|
| `src/shared/` | Generated from `../design/shared`: colours, sizes, texts, icons. Never edit it; change it there and run its `build.mjs`. |
| `src/backend/` | The state of the app over the backend: library, player, likes, covers, looks, and lists whose rows arrive in blocks |
| `src/app/` | Layout, scrolling, router, theme, keys |
| `src/ui/` | Building blocks that know nothing about pages: buttons, slider, menu, dialog, tiles, rows, virtual list and grid |
| `src/menus/` | What can be done with an album, a playlist or a track |
| `src/player/`, `src/shell/` | The player bar, and what stays around the pages |
| `src/pages/` | One pair per page: `album.ts` loads what `Album.svelte` shows |

To add a page, write that pair and add a line to `src/app/routes.ts`. The router calls `load` before it changes the page, keeps the scroll position of every
place in the history, and passes the result to the component.

A long list is a `Rows` from `src/backend/rows.svelte.ts` in a `VirtualList` or `VirtualGrid`. Only what is near the screen exists, and elements are used
again. So a row must not keep state of its own.

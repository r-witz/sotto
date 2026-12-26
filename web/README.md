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
`tests/build.spec.ts` looks at the built files. It fails when all of the app's own JavaScript together, also what is loaded on demand, reaches 50 KB with Brotli, when `backdrop-filter` is lost, or when a
file tells who built it.

## Release

Put `dist/` on any server for static files that

- uses **HTTPS** (browsers give other pages no private storage),
- sends **`Cross-Origin-Opener-Policy: same-origin`** and **`Cross-Origin-Embedder-Policy: require-corp`** with every file, so that the audio thread can make
  the sound itself,
- answers addresses without a file, such as `/album/12`, with `index.html`,
- knows `application/wasm`, and sends the `.br` files to browsers that accept them.

Files in `assets/` have their contents in their name and may be cached forever; all others must not be. `worker.js` has to come **without** `Cross-Origin-Embedder-Policy`: with it, the app
cannot tell a server that refuses this website from one that is not there. `tools/serve.ts` does all of this in 50 lines.

## Where things are

| Folder | What |
|---|---|
| `src/shared/` | Generated from `../design/shared`: colours, sizes, texts, icons. Never edit it; change it there and run its `build.mjs`. |
| `src/backend/` | The state of the app over the backend: library, player, likes, covers, looks, and lists whose rows arrive in blocks |
| `src/app/` | Layout, scrolling, router, theme, keys |
| `src/ui/` | Building blocks that know nothing about pages: buttons, slider, menu, dialog, tiles, rows, virtual list and grid |
| `src/menus/` | What can be done with an album, a playlist or a track |
| `src/player/`, `src/shell/` | The player bar, and what stays around the pages |
| `src/sources/` | Where the music comes from: the first start, folders, signing in, Settings. Loaded on demand |
| `src/worker.ts` | The service worker: starts the app without a network, and changes to a new version at the next start or when the user says so |
| `src/pages/` | One pair per page: `album.ts` loads what `Album.svelte` shows |

To add a page, write that pair and add a line to `src/app/routes.ts`. A page that is not part of every visit belongs into a `Part` (`src/app/part.svelte.ts`), like `src/sources/part.ts`:
its files are fetched when the app has nothing else to do. Keep several pages and dialogs in one part, because each file is compressed on its own. The router calls `load` before it changes the page, keeps the scroll position of every
place in the history, and passes the result to the component.

A long list is a `Rows` from `src/backend/rows.svelte.ts` in a `VirtualList` or `VirtualGrid`. Only what is near the screen exists, and elements are used
again. So a row must not keep state of its own.

## Small code

All of the app has to fit into 50 KB with Brotli. Svelte's runtime takes about a third of that, and only what is used comes along. So:

- **State is always `$state.raw`.** Replace objects and arrays, never change them inside: `list = [...list, one]`. The build refuses `$state`, because its proxies
  are left out of the app.
- **No `{...spread}`** on elements or components. One is enough to bring in the code for every attribute, event and form field that exists (3 KB). Name the properties.
- **No `bind:value`.** Pass `{value}` down and `oninput(value)` up. `bind:this` is fine.
- **Nothing from `svelte/reactivity`, `svelte/motion`, `svelte/transition`, `svelte/animate` and `svelte/store`**, except `createSubscriber`. For a media query there is `media()` in
  `src/app/media.svelte.ts`, for a changing map a new `Map` in `$state.raw`, and for motion CSS or `element.animate()`.
- **A value that never changes is written as text**: `tabindex="0"`, not `tabindex={0}`. Then it is part of the HTML and costs no code.
- **Let CSS decide where it can**: hover, focus, wide or narrow, the first or the last of its kind. An `{#if}` costs about 100 bytes, a class about 30, a rule in the style sheet
  no JavaScript at all.
- **Use the building blocks.** A second component costs more than one more property of the first.

`build/texts.ts` writes every fixed text into the component before Svelte compiles it, so a word costs only its letters. `build/worker.ts` makes the service worker (`src/worker.ts`).

`build/svelte.ts` also turns off the parts of Svelte's runtime for pages made on a server, old syntax and async components. It stops the build if a new version of Svelte
looks different there.

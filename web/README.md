# Sotto for the web

The music player as a web app: Svelte 5 and Vite over the backend's WebAssembly binding. No server of its own: everything stays in the browser.

## Build

Node 24 or newer, and the backend's two WebAssembly files (in `../backend`: once `tools/ffmpeg.sh wasm32`, then `zig build wasm`).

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

The browsers run without windows. Before a test leaves a page in WebKit it waits half a second: WebKit ends a page without letting it save, so a change made in the last 300 ms is lost there. Chromium and Firefox are muted; WebKit cannot be, so give it a silent sound server with `PULSE_SERVER`.
`tests/navidrome.ts` is a small music server that can be made to disappear, to refuse the password or to let no website in; `tests/offline.spec.ts` publishes new versions of the app.
`tests/build.spec.ts` looks at the built files. It fails when the first file of the app reaches 50 KB with gzip, when all of the app's own JavaScript grows, when `backdrop-filter` is lost, or when a
file tells who built it. `tests/readable.spec.ts` tests the shade behind names on covers, with cases that are the same for all three apps.

## Release

`tools/package.sh` puts the app and all that belongs to it into `out/sotto-VERSION-web.zip`. Put `dist/` on any server for static files that

- uses **HTTPS** (browsers give other pages no private storage),
- sends **`Cross-Origin-Opener-Policy: same-origin`** and **`Cross-Origin-Embedder-Policy: require-corp`** with every file, so that the audio thread can make
  the sound itself,
- answers addresses without a file, such as `/album/12`, with `index.html`,
- knows `application/wasm`, and sends the `.br` files to browsers that accept them.

Files in `assets/` have their contents in their name and may be cached forever; all others must not be. `worker.js` has to come **without** `Cross-Origin-Embedder-Policy`: with it, the app
cannot tell a server that refuses this website from one that is not there. `tools/serve.ts` does all of this in 50 lines.

A music server has to allow the app too, since a browser asks it first (CORS). Navidrome and Jellyfin allow every website unless a proxy in front of them takes the headers away. And a
page with HTTPS may only speak to servers with HTTPS, except to the computer it runs on. The app says which of these is wrong where the browser lets it find out: `src/sources/explain.ts`.

## Where things are

| Folder | What |
|---|---|
| `src/shared/` | Generated from `../design/shared`: colours, sizes, texts, icons. Never edit it; change it there and run its `build.mjs`. |
| `src/backend/` | The state of the app over the backend: library, player, likes, covers, looks, and lists whose rows arrive in blocks |
| `src/app/` | Layout, scrolling, router, theme, keys, installing, and what is said when something goes wrong |
| `src/ui/` | Building blocks that know nothing about pages: buttons, slider, menu, dialog, tiles, rows, virtual list and grid |
| `src/menus/` | What can be done with an album, a playlist or a track |
| `src/player/`, `src/shell/` | The player bar, the large player and the panel with what comes next and the lyrics; what stays around the pages |
| `src/sources/` | Where the music comes from: the first start, folders, signing in, Settings |
| `src/more.ts` | Everything that is loaded on demand, in one file |
| `src/worker.ts` | The service worker: starts the app without a network, and changes to a new version at the next start or when the user says so |
| `src/pages/` | One pair per page: `album.ts` loads what `Album.svelte` shows |

To add a page, write that pair and add a line to `src/app/routes.ts`. What is not part of every visit is exported from
`src/more.ts` instead: that file is fetched once the app has nothing else to do, and `more.load()` or `more.now` (`src/app/more.svelte.ts`) has what is in it. It is one file, because
each is compressed on its own. The router calls `load` before it changes the page, keeps the scroll position of every
place in the history, and passes the result to the component.

A long list is a `Rows` from `src/backend/rows.svelte.ts` in a `VirtualList` or `VirtualGrid`. Only what is near the screen exists, and elements are used
again. So a row must not keep state of its own. A `MovableList` is a `VirtualList` whose rows can be dragged, moved with the keys and taken out.

A change that the user can take back goes through `sayChange` (with a message) or `noteChange` (without one, for Ctrl+Z) in `src/ui/overlay.svelte.ts`.

## Small code

The first file, with all that is needed to start and to use the library, has to stay under 50 KB. All of the app's own JavaScript together does not fit into 50 KB:

| 26 December 2026 | Brotli | gzip |
|---|---|---|
| First file | 43.6 KB | 49.1 KB |
| `src/more.ts`, fetched 1.5 seconds later | 21.1 KB | 23.9 KB |
| The service worker | 0.8 KB | 1.0 KB |
| **Together** | **65.5 KB** | **74.0 KB** |
| Svelte's runtime, part of the first file | 14.4 KB | 15.8 KB |

`tests/build.spec.ts` guards the first file, and a ceiling for all of it that may only go down. Whoever raises it adds a line here that says why.

- 61 to 65 KB: the search, with recent searches, the best match, hits in lyrics, and the pages of genres and decades.
- 65 to 66 KB: more shade behind names on pale covers, so that they can be read, taking a track out of the queue with its menu, moving a track with a menu, and the files that Chromium leaves out.

So:

- **State is always `$state.raw`.** Replace objects and arrays, never change them inside: `list = [...list, one]`. The build refuses `$state`, because its proxies
  are left out of the app.
- **No `{...spread}`** on elements or components. One is enough to bring in the code for every attribute, event and form field that exists (3 KB). Name the properties.
- **No `bind:value`.** Pass `{value}` down and `oninput(value)` up. `bind:this` is fine.
- **Nothing from `svelte/reactivity`, `svelte/motion`, `svelte/transition`, `svelte/animate` and `svelte/store`**, except `createSubscriber`. For a media query there is `media()` in
  `src/app/media.svelte.ts`, for a changing map a new `Map` in `$state.raw`, and for motion CSS or `element.animate()`.
- **A value that never changes is written as text**: `tabindex="0"`, not `tabindex={0}`. Then it is part of the HTML and costs no code.
- **Let CSS decide where it can**: hover, focus, wide or narrow, the first or the last of its kind. An `{#if}` costs about 100 bytes, a class about 30, a rule in the style sheet
  no JavaScript at all.
- **No `<svelte:element>`.** It alone costs 2 KB. Write the two elements, and share what is in them with a snippet.
- **What is not needed in the first second belongs into `src/more.ts`**: every page but Home, the library and the album, every dialog, and the menu.
- **Use the building blocks.** A second component costs more than one more property of the first.

`build/texts.ts` writes every fixed text into the component before Svelte compiles it, so a word costs only its letters. `build/worker.ts` makes the service worker (`src/worker.ts`).

`build/svelte.ts` also turns off the parts of Svelte's runtime for pages made on a server, old syntax and async components. It stops the build if a new version of Svelte
looks different there.

## Licence

[GNU General Public License, version 3](../LICENSE)

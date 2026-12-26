# Sotto for the desktop

The desktop app of Sotto, a music player: Rust, [GPUI](https://github.com/zed-industries/gpui), and the library in `../backend` through its Rust binding.
It runs on Linux (Wayland and X11). Windows and macOS are prepared but not tested.

## Build

You need Rust 1.95 or newer, clang, and FFmpeg for the backend, which `../backend/tools/ffmpeg.sh` builds once.

```sh
cargo run                 # the first build takes some minutes
cargo test
cargo clippy --all-targets
cargo fmt
```

## Release

```sh
RUSTFLAGS="--remap-path-prefix=$HOME=." cargo build --release
grep -ac -e "$HOME" -e "$USER" target/release/sotto     # must print 0
```

Publish `target/release/sotto` with the FFmpeg library next to it (`libaeffmpeg.so`, `aeffmpeg.dll`). On macOS it belongs into the folder
`Frameworks` of the bundle. Fonts, icons and pictures are inside the program. Desktops find its icon under the name `org.sotto.Sotto`.

## Where things are

| Folder | What |
|---|---|
| `src/app.rs` | starts the app: library, window, keys |
| `src/music/` | the state layer: the only place that talks to the library. Also the cache of covers |
| `src/router.rs` | the pages the user has been on, with their scroll positions |
| `src/theme.rs` | the colours, sizes and types that are in use, and the accent of the cover |
| `src/shell/` | the frame: backdrop, sidebar, player bar, keys |
| `src/pages/` | one file for each page. `mod.rs` is the only place that knows them all |
| `src/ui/` | building blocks that know nothing about pages |
| `src/menus.rs` | the menus of albums, tracks and outputs |
| `src/media_keys/` | media keys and the music widget of the system |
| `src/shared/`, `assets/shared/` | written by `design/shared/build.mjs`: change the design there, never here |

Rules that keep it fast:

- A view subscribes to the events of [`Music`](src/music/mod.rs) and is drawn again only when something it shows has changed. No timers.
- Lists draw only the rows near the window: [`VirtualRows`](src/ui/virtual_rows.rs).
- What moves all the time is moved by the graphics card: [`bars`](src/ui/bars.rs).
- Colours, sizes, times and texts come from `src/shared`.

A new page: a file in `src/pages`, an entry in `Route`, and one line in `pages::open`. Everything that a page is made of is on the page `blocks`.

[docs/decisions.md](docs/decisions.md) says why things are the way they are, with measurements.

## For tests

| Variable | |
|---|---|
| `SOTTO_DATA` | the data folder, instead of the one of the user. **Always set it in tests** |
| `SOTTO_CACHE` | the folder for covers |
| `SOTTO_PAGE` | `home`, `albums`, `artists`, `search`, `liked`, `settings`, `blocks`, or `album/` and the start of a title |
| `SOTTO_SIZE` | the size of the window, such as `1440x900` |
| `SOTTO_THEME` | `light` or `dark` |
| `SOTTO_SILENT=1` | plays without a sound card |
| `SOTTO_MEASURE=1` | prints the time until the first frame |

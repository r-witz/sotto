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
tools/package.sh          # makes out/sotto-VERSION-SYSTEM
```

The folder has everything that belongs to the app on the system where the script runs: the program with the FFmpeg library, and what the system
wants to know about it, from `packaging/`. Fonts, icons and pictures are inside the program. The script stops when the name or the home folder of
whoever builds it is in one of the files. It has run on Linux only. A program for Linux runs where the C library is at least as new as where it was built, so build releases on an
old system.

## Where things are

| Folder | What |
|---|---|
| `src/app.rs`, `src/notice.rs` | starts the app: library, window, keys. The notice comes when the library cannot be opened |
| `src/sources.rs`, `src/sign_in.rs`, `src/secrets.rs` | choosing folders and servers, signing in, and where the tokens are kept |
| `src/trouble.rs` | says what went wrong while music plays or is read |
| `src/music/` | the state layer: the only place that talks to the library. Also the cache of covers |
| `src/router.rs` | the pages the user has been on, with their scroll positions |
| `src/theme.rs` | the colours, sizes and types that are in use, and the accent of the cover |
| `src/shell/` | the frame: backdrop, sidebar, player bar, keys |
| `src/pages/` | one file for each page. `mod.rs` is the only place that knows them all |
| `src/ui/` | building blocks that know nothing about pages |
| `src/menus.rs` | the menus of albums, tracks and outputs |
| `packaging/` | what each system wants to know about the app: icon, version, description |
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
| `SOTTO_DATA` | the data folder, instead of the one of the user. **Always set it in tests.** Tokens of servers then stay in it, and not in the keyring |
| `SOTTO_CACHE` | the folder for covers |
| `SOTTO_PAGE` | `home`, `albums`, `artists`, `search`, `liked`, `settings`, `settings/sound`, `settings/look`, `blocks`, or `album/` and the start of a title |
| `SOTTO_SIZE` | the size of the window, such as `1440x900` |
| `SOTTO_THEME` | `light` or `dark` |
| `SOTTO_SILENT=1` | plays without a sound card |
| `SOTTO_MEASURE=1` | prints the time until the first frame |

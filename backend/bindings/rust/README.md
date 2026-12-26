# Sotto for Rust

A safe Rust crate around `include/sotto.h`, without dependencies. It is made for desktop apps.

```rust
use sotto::{Config, Event, Filter, Item, Library, Sort, TrackId};

let mut library = Library::open(Config { data_folder: "/tmp/sotto".into(), ..Config::default() })?;
library.use_files()?;
library.add_folder("/home/me/Music")?;
while let Some(event) = library.wait(std::time::Duration::from_secs(60)) {
    if event != Event::Library { continue }
    let tracks = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    for track in library.rows(&tracks).iter().flatten() { println!("{} by {}", track.title(), track.artist_name()) }
    library.play_tracks(&tracks, Some(0), false, None)?;
}
```

`cargo doc --open` shows the whole API. A complete program without sound is in `examples/terminal.rs`:

```sh
cargo run --example terminal -- DATA_FOLDER MUSIC_FOLDER [WORDS]
```

## Two handles

- **`Library`** exists once, for the part of the app that draws. It returns texts and events, and can do everything that
  `Sotto` can.
- **`Sotto`** is for all other threads: commands, lists, pictures and states. It is cheap to clone.

The C library may free its texts when the event `Source` is read. So a text borrows the `Library`, and reading an event
borrows it mutably. Code that holds a text for too long does not compile.

There are three ways to wait for events: `next_event` returns at once, `wait` blocks a thread, and `event().await` works
in any executor.

## Building

You need Rust 1.88, clang and FFmpeg's library:

```sh
../../tools/ffmpeg.sh linux-x86_64
cargo build
```

`build.rs` compiles the C sources itself. `CC` names another compiler, and `SOTTO_FFMPEG` the folder of another
`libaeffmpeg`. On Linux, music servers need libcurl on the computer. Everything else works without it.

### Publishing a program

`cargo run` finds FFmpeg by itself. A published program needs the library in its own folder, and this in its `build.rs`:

```rust
fn main() { println!("cargo::rustc-link-arg-bins=-Wl,-rpath,$ORIGIN"); } // DEP_SOTTO_FFMPEG is the file to copy
```

The compiled C code contains no path of your computer, but the panic messages of Rust contain your home folder. Remove it,
and check the result:

```sh
RUSTFLAGS="--remap-path-prefix=$HOME=." cargo build --release
grep -ac -e "$HOME" -e "$USER" target/release/PROGRAM    # must print 0
```

## Testing

```sh
node ../web/test/music.mjs FOLDER 100         # makes 100 tracks; needs ffmpeg
MUSIC=FOLDER cargo test                       # without MUSIC, the tests that need music do nothing
cargo +nightly miri test --test miri          # the Rust side, with a stand-in for the C library
python3 tools/gen_sys.py --check              # whether src/sys.rs matches sotto.h; without --check it writes the file
cargo run --release --example cost -- FOLDER  # what the safe layer costs, compared with the C functions
```

- **Sanitizers:** `SOTTO_CFLAGS=-fsanitize=address RUSTFLAGS=-Zsanitizer=address cargo +nightly test --target
  x86_64-unknown-linux-gnu --test library`. For the thread sanitizer, write `thread` instead of `address` and add
  `-Zbuild-std`.
- **DSD:** part of the test `dsd` runs only with `NO_SOUND_CARD=1`. Set it in a container without a sound card, with a
  `PULSE_SERVER` that has no real output.

## Known limits

- Built and tested on Linux with x86-64 only.
- Manual mode, and a host of your own for files or requests, are not wrapped. Use `sotto::sys` for them.

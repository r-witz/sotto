# Sotto

**Everything a music app does, except drawing it. In one C library.**

Sotto scans folders, talks to music servers, keeps the library, searches it as you type, plays without
gaps, and prepares covers and colours. Your app asks for rows and draws them. The same code runs on the
desktop, on phones and in a browser.

```c
sotto_list *albums = sotto_get_list(s, SOTTO_ALBUM, SOTTO_EVERYTHING, 0, SOTTO_SORT_NAME, SOTTO_FILTER_NONE, "");
sotto_play(s, SOTTO_ALBUM, albums->ids[0], 0, 0);
```

## What it does

- **Library.** Local folders, or a Navidrome (and other Subsonic servers), Jellyfin or Plex server. Likes
  and playlists sync both ways. Moved and renamed files keep their likes and play counts.
- **Player.** Gapless playback, crossfade, a ten-band equaliser, equal loudness, a queue with undo, and a
  shuffle that keeps songs of one artist apart. It says when the output is bit-perfect, and if not, why.
- **Formats.** FLAC, ALAC, WAV, MP3, AAC, Opus, Vorbis, WavPack, APE, DSD, WMA and more, decoded by FFmpeg.
- **Search.** Finds tracks, albums, artists, playlists and lyrics by parts of words, and forgives typing errors.
- **Pictures.** Covers at the size you draw them, and readable colours taken from the cover.
- **Offline.** Streamed music is cached, and downloads stay until they are removed.

It is made to be light: 100,000 tracks open in about 20 ms and take about 80 MB of memory, a search takes a
fraction of a millisecond, and when nothing plays, nothing wakes up. [Measurements](docs/measurements.md)
says how that was measured.

## Try it

You need [Zig](https://ziglang.org) 0.17.1, `make`, `perl`, `curl` and Bash.

```sh
tools/ffmpeg.sh linux-x86_64     # once: downloads FFmpeg, checks it and builds the part we need
zig build
zig-out/bin/sotto-cli            # a small player for the terminal; type "help"
```

[Building](docs/building.md) covers the other platforms.

## Use it

```c
#include <sotto.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 3) return 1; // a folder for Sotto's own data, and a folder with music
    sotto *s;
    int32_t problem = sotto_open(&(sotto_config){ .size = sizeof(sotto_config), .data_folder = argv[1] }, &s);
    if (problem) { fprintf(stderr, "%s\n", sotto_problem_text(problem)); return 1; }

    sotto_use_files(s);
    sotto_add_folder(s, argv[2]); // returns at once; the scan runs in the background

    for (;; usleep(50000)) { // a real app sleeps until sotto_host.wake is called
        for (sotto_event e; sotto_next_event(s, &e);) {
            sotto_scan_state scan;
            sotto_track track;
            sotto_get_scan(s, &scan);
            if (e.type == SOTTO_EVENT_SCAN && !scan.running) sotto_play(s, SOTTO_EVERYTHING, 0, SOTTO_ANY, 1);
            if (e.type == SOTTO_EVENT_TRACK && sotto_get_tracks(s, &e.id, 1, &track)) printf("%s - %s\n", track.artist_name, track.title);
        }
    }
}
```

Three rules explain most of the interface:

1. **Calls return at once**, from any thread. What takes time happens in the background and ends in an event.
2. **Ask while you draw.** Lists and rows come from memory in microseconds, so ask only for the rows on screen.
3. **When an event says that something changed, ask again.** There is no state to keep in step.

[`include/sotto.h`](include/sotto.h) is the whole interface, with every rule next to the function it is about.
There are bindings for [Rust](bindings/rust), [Dart and Flutter](bindings/dart) and [the web](bindings/web).

## Where it stands

Version 0.1. The library is complete and heavily tested, but it has not been in an app that people use every
day. Linux is where it was developed and tested most.

| Platform | State |
|---|---|
| Linux x86-64 | everything tested, with sound |
| Web | tested in Chromium, Firefox and WebKit |
| Android | tested in emulators, never on a phone |
| Windows | parts tested in Wine, never on Windows |
| macOS, iOS | compiled only; sound needs a build on a Mac |

Navidrome and Jellyfin were tested with real servers. Plex was only tested with a simulated one.
[Known limits](docs/limits.md) lists what does not work, or not as you might expect.

## Documentation

| | |
|---|---|
| [Architecture](docs/architecture.md) | the modules, the threads, and why it is built this way |
| [Building](docs/building.md) | every platform, build options, releases |
| [Testing](docs/testing.md) | tests, fuzzers and benchmarks |
| [Sound](docs/audio.md) | formats, bit-perfect output, DSD, damaged files, battery |
| [Servers](docs/servers.md) | how syncing works, and what each server can and cannot do |
| [Colours](docs/colours.md) | how the colours of a page are taken from a cover |
| [Known limits](docs/limits.md) | what to expect |
| [Measurements](docs/measurements.md) | speed, compared with others, and what did not help |
| [Contributing](CONTRIBUTING.md) | the rules for code and tests |

## Licence

Sotto itself has no licence yet: until it gets one, all rights are reserved.

It uses FFmpeg (LGPL 2.1 or later) as a separate library, and contains miniaudio, Opus and Wuffs, which have
permissive licences. If you ship an app with Sotto, read [what the LGPL asks of you](docs/audio.md#licences).
[`vendor/`](vendor) lists all third-party code.

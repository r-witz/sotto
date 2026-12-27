# Architecture

Sotto is one C library behind one header, `include/sotto.h`. Front ends only draw. Behaviour that every app
needs lives here, so that it exists once and is the same everywhere.

## Goals

In this order:

1. **Right.** No crash, no hang, no lost like and no wrong sample, whatever the file, the server, the disk or
   the timing does.
2. **Fast and light.** Old phones, small batteries and libraries of 100,000 tracks. A frame lasts 8 ms at
   120 Hz, so a call made while drawing has to take microseconds. Nothing polls: idle means no wake-ups.
3. **Small.** Code size on Android arm64 counts. A dependency needs a measured reason.
4. **Clear.** Little code, plain names, and comments only for what the code cannot say.

## Modules

```
your app        Flutter, GPUI, a web page ...
──────────────────────────────────────────────────────────────────────────
sotto.h         sotto*.c         threads, events, and the calls of the interface
──────────────────────────────────────────────────────────────────────────
                library*.c  lists.c  home.c     tracks, albums, likes, playlists
                player.c  queue.c               what plays, and what comes next
                server*.c  subsonic.c  jellyfin.c  plex.c  hifi.c     music servers
                stream*.c  pieces.c             music that arrives while it plays; downloads
                scan.c                          folders → tags → library
──────────────────────────────────────────────────────────────────────────
                tags*.c     what a music file says about itself
                search.c    the index          text.c    folding and sorting text
                store*.c    files that survive a crash
                image*.c  pictures.c  cache.c   covers
                audio*.c    decoding and output, on FFmpeg and miniaudio
                color.c     the colours of a cover
                net.c  json.c  host_*.c         requests
──────────────────────────────────────────────────────────────────────────
                base.c      memory, strings, threads, time
```

The modules in the lower block do not know each other, or anything about Sotto. `audio.h` and `color.h` could
be used on their own. Each file starts with a comment that says what it does. A header in `src/` is the
contract between two modules; `*_in.h` and `*_own.h` are private to the files of one module.

## Decisions

**The library lives in memory.** Lists, rows and search never touch the disk. On disk there is a snapshot,
which is mapped at the start, and a journal of what changed since.

**Strings never move** until the source is closed. A front end can keep pointers, and nothing is copied to
draw a row.

**Any thread may call.** One lock guards the library and is held for microseconds. Slow work such as files,
network and pictures happens outside it and is put in with short steps. The player has a lock of its own. No
lock is held while calling out, neither to the host nor to another module.

**Manual mode for the web.** With `manual = 1` there are no threads, and `sotto_pump` does everything in small
steps.

**The host makes the requests**, because the system's HTTP client has the certificates, the proxy settings,
HTTP/2 and a radio that can sleep. Hosts for Linux and macOS (libcurl) and for Windows (WinHTTP) are included.

**Sources differ only in how they fill the library.** After a sync, music from a server is as quick to browse
as local files.

**What the user made is kept twice.** Likes, playlists and play counts are in a second file besides the
library. When one file is damaged, the other is used.

**Text for people is written by the front end.** The library returns codes, so it needs no translation.

## Adding a music service

1. Give it a number in `sotto_source_type` in `sotto.h`, without leaving a gap.
2. Write a file like `subsonic.c`: an `so_protocol`, which says how to ask for tracks, playlists and likes, and
   the sign-in.
3. Add a row to `services` in `server.c`: the name of its folders, its port, and the two parts of step 2.
4. If the service plays by itself and gives us no sound, implement `so_elsewhere` from `player.h`.
   `tests/test_player.c` has two made-up examples. The interface does not yet tell the app that the equaliser,
   crossfade and output choice have no effect for such a source.

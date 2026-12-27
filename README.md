# Sotto

A calm music player for your own music, on the desktop, on the phone and in the browser. No account, no ads, and nothing about you leaves your devices.

| | | | |
|---|---|---|---|
| ![Home](mobile/test/goldens/home-pins-390-light.png) | ![An album](mobile/test/goldens/album-390-light.png) | ![Now playing](mobile/test/goldens/now-390-dark.png) | ![The library](mobile/test/goldens/library-390-dark.png) |

## What it does

- Plays **local files**, or the music on your own **Navidrome, Jellyfin or Plex** server. Likes and playlists are synced with the server in both directions.
- Plays **Tidal** through your own [hifi-api](https://github.com/r-witz/hifi-api), with a key. Likes and playlists stay on the device.
- Plays albums without gaps: FLAC, ALAC, WAV, MP3, AAC, Opus, Vorbis, WavPack, APE, DSD, WMA and more. With an equaliser, crossfade and the same volume for every track, if you want them.
- Finds albums, artists, tracks and lyrics while you type, even with typing errors.
- Takes its colours from the cover of the music that plays, in a light and a dark theme.
- Has playlists, likes, lyrics, a queue, downloads from your server, and a Home page that you arrange yourself.

## Download

Everything is on the [releases page](https://github.com/r-witz/sotto/releases).

| System | File | How |
|---|---|---|
| Linux, x86-64, glibc 2.35 or newer | `sotto-VERSION-linux-x86_64.tar.gz` | `tar xf FILE -C ~/.local --strip-components=1`, then start Sotto from the menu, or `~/.local/bin/sotto` |
| Windows 10 and 11 | `sotto-VERSION-windows-x86_64.zip` | unpack it and start `sotto.exe`. It is not signed, so Windows asks first |
| Android 7 or newer | `sotto-VERSION-android.apk` | open it on the phone |
| Web | `sotto-VERSION-web.zip` | for your own server; `README.txt` in it says how |

There is no version for iPhone, iPad and Mac yet: the code is prepared, but building it needs a Mac.

**This is an early version.** It was tested on Linux, in an Android emulator, in Chromium, Firefox and WebKit, and in Wine. It has not been tried on a real Windows computer, and hardly on real phones.
If something goes wrong, please [open an issue](https://github.com/r-witz/sotto/issues).

## How it is made

One library does everything except drawing, and each app only draws. So all of them behave the same.

| Folder | What | Made with |
|---|---|---|
| [`backend/`](backend) | the library: scanning, servers, search, playing, covers and colours | C, FFmpeg |
| [`desktop/`](desktop) | the app for Linux and Windows, prepared for macOS | Rust, GPUI |
| [`web/`](web) | the app for browsers | Svelte 5, WebAssembly |
| [`mobile/`](mobile) | the app for Android, prepared for iOS | Flutter |
| [`design/`](design) | the rules of the design, and one source for colours, sizes, icons and texts | |

The README in each folder says how to build, test and release it.

## Licence

Sotto is free software under the [GNU General Public License, version 3](LICENSE). It contains parts by others under their own licences:
[the libraries of the backend](backend/vendor), [GPUI](desktop/vendor) and [Inter](design/shared/fonts). The downloads bring all of these texts.

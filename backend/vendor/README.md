# Third-party code

Sotto uses four libraries. wuffs and miniaudio are in this folder, unchanged. `tools/ffmpeg.sh` downloads FFmpeg and Opus,
checks their SHA-256 sums, applies the patches below, and builds `libaeffmpeg` from them. Its result goes to `ffmpeg/out`,
which is not in the repository.

| Library | Version | Licence | Used for |
|---|---|---|---|
| [wuffs](#wuffs) | 0.4.0-alpha.13 | Apache 2.0 | reading pictures |
| [miniaudio](#miniaudio) | 0.11.26 | public domain or MIT-0 | sound cards |
| [FFmpeg](#ffmpeg) | 9.1 | LGPL 2.1 or later, as built here | reading and decoding music |
| [Opus](#opus) | 1.6.1 | BSD | decoding Opus, as part of `libaeffmpeg` |

[docs/audio.md](../docs/audio.md#licences) says what these licences ask of an app.

## wuffs

Decodes WebP, GIF and BMP, and unpacks PNG. It is written in a language that proves that no read or write is out of
bounds.

- Version: 0.4.0-alpha.13+4116.20261212, one file
- SHA-256: `5b2475dcc2488cace29dc9e62d94b509c2176b8a5e0529387c8c4d369784ad6b`

## miniaudio

Plays sound on all systems.

- Version: `miniaudio.h` of the tag 0.11.26
- SHA-256: `6b376c7fbb1352ba1e0e432ab66069b335ea9405e45cb6c30b97ef0f3c9c3e0e`

## FFmpeg

- Archive: `ffmpeg-9.1.tar.xz`
- SHA-256: `1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433`
- Signed with the key `FCF986EA15E6E293A5644F10B4322F04D67658D8`. The script checks only the SHA-256.

`ffmpeg/functions.txt` lists the functions that Sotto calls. They get the prefix `aeff_`, so that an app can also contain
another FFmpeg.

### Patches

The files are in `ffmpeg/patches`.

| Patch | What it changes | Origin |
|---|---|---|
| `0001-wavpack-channel-count-only` | opens WavPack files that state how many channels they have, but not which | Sotto |
| `0002-ogg-search-further` | searches 1 MB instead of 64 KB for the next Ogg page after damage | Sotto |
| `0003-ogg-time-after-a-jump` | corrects the time after a seek in Ogg files. It was wrong by up to half a second in files of old encoders, and missing in Speex | Sotto |
| `0004-ape-24-bit` | decodes 24-bit Monkey's Audio correctly; some parts were wrong | FFmpeg after 9.1, commits 5b1fe15c8d to 73a7c790fd |
| `0005-ac3-long-packet` | does not read past the end of an AC-3 packet that is longer than the buffer | FFmpeg after 9.1, commit d76cd9002c |
| `0006-wav-packed-after-silence` | recognises AC-3 in a WAV file after leading silence. It was played as noise | Sotto |
| `0007-wav-caf-zeros-behind` | ignores zeros after the music in WAV and CAF, as a broken download leaves them | Sotto |

### Parts that are not built

`tools/ffmpeg.sh` removes FFmpeg's messages, the help texts of its options, and its descriptions of codecs that are not for
sound. `tools/leave_out.c` replaces functions that decoding music never reaches, such as encoders and decryption. The
demuxers, parsers and decoders are complete.

There are no unwind tables, so a crash report shows the line inside FFmpeg but not its callers.

## Opus

Sotto uses this library instead of FFmpeg's own Opus decoder, which fails 3 of the 12 official test vectors.

- Archive: `opus-1.6.1.tar.gz`
- SHA-256: `6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1`

## Build tools

On x86-64, `tools/ffmpeg.sh` also downloads the assembler NASM 2.16.03 if none is installed, and checks its SHA-256. It is
not part of the result.

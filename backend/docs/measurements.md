# Measurements

How fast Sotto is, compared with well-known alternatives, and which ideas did not help. The figures were taken in December
2026 on one laptop (Core i9-13900H, about 5 GHz, Linux), one thread, and are the state of 0.1. Take them as orders of
magnitude, and measure on your own machine with `bench/` before you rely on one.

## At a glance

| What | Sotto | Compared with |
|---|---|---|
| Open a library of 100,000 tracks | 6.8 ms, or 19.6 ms if not in the disk cache | |
| Memory for 100,000 tracks | 81 MB | |
| First scan of 100,000 small files | 3.3 s | |
| Scan that finds nothing new | 0.18 s | |
| Rows, lists and pages | | 4 to 139 times as fast as SQLite with an index for every screen |
| The 30 albums added last | 27 µs | SQLite: 7 µs |
| Search in 100,000 tracks, each key | 0.12 ms on average, 0.87 ms at worst | |
| 1,000 likes, each safely on disk | | about as fast as SQLite |
| Cover of 320 px from a JPEG of 1500 px | 4.4 ms | Pillow needs 1.9 times the cycles |
| First sync with 50,000 tracks on Navidrome | 1.04 s, 4 ms when nothing changed | |
| Start another list | 0.35 ms | mpv: 2.3 ms |
| Seek | 0.9 to 2.0 ms | mpv: 0.7 ms |
| Wake-ups in 12 s of playing | 1,178 | mpv: about 3,300 |

In a browser, 20,000 tracks were scanned in 1.7 s (Firefox), 2.3 s (WebKit) and 4.6 s (Chromium), and opened again in 0.3 s
or less.

## Where others are better

- **Seeking:** mpv is faster, because Sotto decodes 10 seconds ahead after each jump.
- **Small JPEGs at nearly full size, and WebP:** Pillow needs fewer cycles.
- **The last albums added:** SQLite reads 30 rows, Sotto sorts the whole list.
- **Speex, DTS and AMR** decode 10 to 20 % slower than with a full FFmpeg build. That saves 74 KB on Android.

## Tags

19 files of 12 formats, 1.5 to 18 MB: Sotto reads 39 KB in 2.8 steps per file, TagLib 283 KB in 113 steps. Time per file in
µs, Sotto / TagLib: MP3 6.8 / 53, FLAC 5.3 / 34, M4A 8.8 / 145, Ogg 8.7 / 737, WAV 5.6 / 42.

- The first read is 16 KB. With 4 KB there were more reads, with 64 KB more bytes; neither was faster.
- Tags in old encodings are recognised for Russian, Ukrainian, Bulgarian, Japanese, Chinese (GB 2312) and Korean in 97 to 100 %
  of short texts, for Serbian in 79 %. Western and Central European text was never mistaken for another language.

## Search

Tested with 100,000 real tracks from MusicBrainz. The wanted track came first for:

| | First | In the first 10 |
|---|--:|--:|
| **Sotto** | 94.5 % | 98.7 % |
| The published rules of Meilisearch, re-implemented | 83.7 % | 89.0 % |
| fzf | 71.5 % | 82.5 % |
| SQLite FTS5 | 57.2 % | 60.2 % |

These are 600 queries made from tracks: cut short, misspelt or written together (200 for fzf). In a blind test with 189
queries written by hand, the wanted track came first in 95 % and among the first ten in 99.5 %.

- What made it fast: lists of texts for each word, an upper bound for each document, and an exact score only for the best.
- Dropped because they brought nothing: a second, quicker bound in vector code, copying all lists first, and reusing the
  score of the track before.

## Pictures

- JPEG is decoded at a reduced size close to the one needed, instead of whole. Leaving out more detail was visible.
- Scaling uses spline36. Averaging gave moiré, and scaling in linear light gave dark edges.
- Small covers are kept as JPEG at quality 90 in a few large files: 583 MB for 5,000 albums in three sizes. Raw pixels would
  need 10 GB. One file for each picture was 12 to 27 times slower to write and to open.

**Memory for covers.** An app that keeps the covers it draws holds each one twice. Simulated with 10,000 albums, covers from the
disk cache, lists scrolled both ways at 4 to 100 rows a second (`bench/bench_covers.c`), memory in use at the end:

| `picture_memory` | Desktop, 340 px | Phone, 480 px |
|---|--:|--:|
| 64 MB | 119 MB | 126 MB |
| 8 MB | 88 MB | 71 MB |

- With 8 MB no cover came later than with 64 MB, and none stayed empty for longer. The app's own copies, 24 and 32 MB, are
  included.
- A plain limit of 8 MB would have been wrong: an app asks in every frame for more covers ahead than fit, so they pushed each
  other out and were decoded up to 100 times as often. So a picture now stays for 250 ms after it was made or asked for.
- The price is that covers are decoded again when somebody scrolls back and forth, about 1 ms of processor time each.

## Library and storage

- Checking a snapshot with a 64-bit hash instead of a CRC made opening 100,000 tracks about ten times faster.
- A like on disk costs one write of about 1 KB on ext4. SQLite needs three writes and 11 KB.
- On f2fs, the file system of many Android phones, one `fsync` can lose a write in a power cut. Sotto does a second one
  there: no loss in 12,000 simulated power cuts.
- 14.4 million simulated power cuts and 10,000 in a virtual machine on ext4, f2fs and btrfs lost nothing that was reported
  as saved.

**One repair was written and dropped.** After a library file that cannot be read, an album can get another number, so a pin
can lead to another album ([Known limits](limits.md#library)). The repair took about 500 lines and a new kind of record, and
was still wrong in some of 40,000 random cases. `test_library albums` shows the problem; it is not part of the normal run.

## Sound

Speed of decoding divided by a bare FFmpeg loop, above 1 is faster: FLAC 0.96, MP3 0.94, AAC 0.91, Opus 1.00, WAV 1.52. The
resampler reaches 0.7 to 1.75 times the speed of soxr at its best quality.

- Sotto first had decoders of its own. FFmpeg replaced them: it was faster for most formats and supports many more.
- FFmpeg's own Opus decoder would save 75 KB, but fails 3 of the 12 official test vectors. Sotto uses libopus.
- FFmpeg is compiled for size except where the time goes. For Android arm64 that took the library from 2.65 to 1.59 MB, and
  FLAC, MP3, AAC and Opus stayed as fast.
- Closing an output waits 60 ms after the last sample. Without that, every closing clicked on PipeWire.

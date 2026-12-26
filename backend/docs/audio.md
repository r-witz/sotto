# Sound

`src/audio.h` and `src/audio_*.c` open music files, decode them exactly and play them without gaps. FFmpeg
decodes, Sotto's own player stands in the middle, and miniaudio talks to the sound card. What plays, and when, is
decided one level up, in `src/player.c`.

- `ae_source` is one open file. It reads exact samples and seeks to an exact sample.
- `ae_player` holds two sources, a decoding thread, and a real-time output that never waits or allocates. It does
  gapless joins, crossfade, volume, equaliser, resampling and equal loudness.
- `ae_device` is the sound card, opened at the rate, channels and sample format of the track. It knows how long a
  sample takes to reach the speaker, so the position you see is the one you hear.
- `ae_outputs` lists the outputs and reports when they change.

## Formats

| | |
|---|---|
| Lossless | FLAC (also in Ogg, MP4 and Matroska), ALAC, WAV, W64, AIFF, CAF, AU, WavPack, APE, TAK, TTA, Shorten, WMA Lossless, TrueHD, MLP |
| Lossy | MP3, MP2, AAC and HE-AAC, Vorbis, Opus, Musepack, WMA, AC-3, E-AC-3, DTS, Speex, AMR |
| DSD | DSF and DFF, DSD64 to DSD1024 |

Not supported: encrypted files, MP3 without a bit rate ("free format"), and more than 8 channels. DFF files
compressed with DST are not added to the library.

**Exact.** Samples, length and jumps are tested sample by sample. The length is exact except for raw AAC, AC-3, DTS,
WMA, Matroska, joined Ogg files, and MP3 without a LAME or iTunes header. A raw AAC file with a varying bit rate can
be reported up to 46 % too long.

**Gapless.** Tracks join to the sample in every format that says how much padding it has. An MP3 or raw AAC file that
does not say keeps its padding of about 50 ms.

**Small inexactness that remains:**

- Some jumps in Vorbis inside Matroska at 88.2 and 96 kHz can be off by 64 samples, because Matroska stores whole
  milliseconds.
- AC-3 packed in WAV jumps to a wrong place when the file has stray bytes or pauses in the middle.
- After a seek in HE-AAC, the artificial noise of the high band differs from a straight read. It does not click.

## Bit-perfect output

`sotto_get_path` says what happens between the file and the speaker, and `exact` is set only when every sample
arrives as it is in the file. That needs `sotto_sound.direct`, an output with `can_direct`, volume 100, and no
equaliser, crossfade or equal loudness.

- Through PipeWire, PulseAudio or any system mixer it is never reported as bit-perfect, because the system may change
  the sound.
- A card that accepts 32 bits but uses only 24 is not recognised as such.
- After a pause or a seek the sound fades in over 8 ms. Those samples differ from the file, and the path does not
  mention it.

This was tested with a laptop's own sound card and with simulated ones. WASAPI exclusive mode, Android's bit-perfect
mode and external converters were never tried.

## DSD

DSD is converted to PCM at an eighth of its rate, unless you allow the output to receive it unconverted. It is then
packed as DoP 1.1. This works on Linux only, through ALSA.

**Ask the listener first.** No system can tell whether a converter understands DoP. One that does not plays a quiet
noise instead of the music. `sotto_set_dsd` allows it for one output, and it stays off until then.

Unconverted output also needs `sotto_sound.direct`, volume 100, no equaliser and no equal loudness. When something is
missing, DSD is converted and `sotto_get_path` says why.

- The card runs at a sixteenth of the DSD rate: 176.4 kHz for DSD64, 352.8 kHz for DSD128 and 705.6 kHz for DSD256.
- While a card is open for DoP it receives nothing else, not even in pauses. Changing between DSD and PCM leaves a
  short gap.
- The permission belongs to one converter in one port. In another USB port it is off again.
- Behind an optical or coaxial output nobody can know what is plugged in: another converter there gets DoP too.

Every frame that reaches a simulated card is compared with the file, bit for bit. **It was never tried with a real
converter.**

## Damaged files

A broken part becomes a short fade out and in, and the clock keeps running. FLAC, WavPack and Ogg have checksums, so
damage is always noticed there. MP3, AAC, ALAC, DSD and WAV have none: a changed bit can give wrong samples that nobody
can tell from music. They are limited in loudness.

An MP4 in fragments is the weak spot: one wrong bit in the head of a fragment can stop the file there, or put up to 17
seconds of silence into it.

## Battery

Playing a 48 kHz file into a silent PipeWire output, all threads together:

| | Wake-ups a second | Processor seconds an hour |
|---|--:|--:|
| playing | 17 | 6 (FLAC), 11 (Opus) |
| playing, after `sotto_rest` | 4.2 | 4 (FLAC), 8.5 (Opus) |
| paused | 0 | 0 |
| mpv, playing | 794 (FLAC), 1,652 (Opus) | 53, 74 |

In the Android emulator, playing wakes the processor about 33 times a second, also after `sotto_rest`.

## Size

The two libraries for Android arm64 together are about 1.1 MB as a download, for the sound alone.
[ports/README.md](../ports/README.md) has the sizes for every platform.

## Licences

miniaudio, Opus and Wuffs have permissive licences: keep their notices. FFmpeg is under the LGPL 2.1 or later, and is
built here without its GPL parts, so its licence allows any app to use it. If you give an app with it to others, you must:

1. **Keep FFmpeg a library of its own** (`libaeffmpeg`), so that a user could replace it. Do not link it statically.
2. **Say so in the app**: it uses FFmpeg under the LGPL 2.1. Include that text (`vendor/ffmpeg/COPYING.LGPLv2.1`) and
   the one of Opus.
3. **Offer the source of exactly this FFmpeg**: the original archive, the patches and `functions.txt` in `vendor/ffmpeg`,
   and `ffmpeg.sh`, `target.sh` and `leave_out.c` in `tools`. A link next to the download of your app is enough.
4. **Not forbid reverse engineering** for the purpose of such changes.

App stores that stop users from replacing a library, such as Apple's, are a known open question. AAC, AC-3 and DTS may
be covered by patents. This is a summary, not legal advice.

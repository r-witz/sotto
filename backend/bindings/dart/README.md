# Sotto for Dart and Flutter

A Dart package around `include/sotto.h`, with extras for Flutter: covers as images, and the lock screen, headset and
folders of a phone. Your app only draws.

```dart
import 'package:sotto/flutter.dart';

final sotto = await Phone.open(channel: 'Playback');    // on a phone
final sotto = Sotto.open(dataFolder: '/some/folder');   // everywhere else

final albums = sotto.albums(sort: Sort.name, find: 'blue');
Text(albums[7].title);
Image(image: CoverImage(sotto, albums[7].cover, 200));
sotto.play(albums[7]);

sotto.events.listen((e) {
  if (e.type == EventType.player) setState(() {});
});
```

A program without Flutter imports `package:sotto/sotto.dart`, which has everything but `CoverImage` and `Phone`.
`example/` is a small app with one screen.

## Using it

- **Open one `Sotto` for each data folder**, and use it only in the isolate that opened it. `close` saves. A hot restart
  closes it too.
- **Call it directly from the UI isolate.** Every call returns at once. Longer work ends with an event.
- **A list (`Rows`) holds ids.** Its rows are read when you access them, 32 at a time, and again after something has
  changed. New tracks do not appear in an old list: request a new one at `EventType.library`.
- **After `EventType.source`, start again.** Reading more rows from an old list, or anything after `close`, throws a
  `StateError`. Rows that you already have stay valid.
- **A cover keeps its id when its picture changes.** Rebuild at `EventType.covers`, and `CoverImage` shows the new picture.
- **A failed call throws a `SottoException`** with a `Problem`.
- **On Android there are two ways to local music.** `Phone.askForMusic` gives all music of the device after one question, and
  reads fast, but Android hides pictures and lyrics beside the tracks and files it has not indexed yet. `Phone.pickFolder`
  gives one folder with everything in it.
- **A `Picture` is memory of the C library.** `free` returns it at once, otherwise the garbage collector does.
  `CoverImage` handles this for you.

## Building

```sh
tool/build.sh linux-x64 android-arm64      # also: android-arm, android-x64; on a Mac ios-arm64, ios-sim-arm64, ios-sim-x64
```

This builds the libraries into `native/out`, and `hook/build.dart` adds them to your app. You need Zig 0.17.1, for
Android `ANDROID_NDK_HOME`, and first FFmpeg for each platform: see [Building](../../docs/building.md).

An Android app has to name `app.sotto.SottoActivity` as its activity. An iOS app needs `UIBackgroundModes: audio`.

**Publish release builds only.** Profile and debug builds of Flutter contain the paths of the sources, and with them the
name of your home folder. `test/private_test.dart` checks this for the example, or for the app in `SOTTO_SHIPPED`.

## Testing

| Command | What it tests |
|---|---|
| `dart test test` | the binding, HTTP, closing, damaged data |
| `flutter test test_flutter` | pictures, and what the lock screen is told. Run it with `--enable-impeller` too |
| `dart run bench/fuzz.dart FOLDER SECONDS [SEED]` | random calls, including closing and opening |

The benchmarks need music, which `bench/make.dart` makes:

```sh
dart run bench/make.dart MUSIC 10000                          # 10,000 albums with 20,000 tracks
dart build cli -t bench/calls.dart -o OUT
taskset -c 2 OUT/bundle/bin/calls DATA MUSIC                  # the cost of each call
cd example && flutter run --profile -t bench/scroll.dart      # frame times
cd example && flutter run --profile -t bench/phone.dart       # on a phone: keystore, a server, scanning a folder
```

`bench/calls.dart` counts processor cycles, on Linux with x86-64 only. If the processor has two kinds of cores, pin it to
a fast one, as above.

## What a call costs

In thousands of cycles, with 20,000 tracks, measured on a Core i9-13900H. A frame at 120 Hz has about 25,000 of them, so
no call needs another isolate.

| Call | Median | 99th percentile |
|---|--:|--:|
| the state of the player | 2 | 4 |
| a row in memory | 0.4 | 0.8 |
| 32 new rows of albums | 100 | 260 |
| all albums by name | 340 | 620 |
| a search, for each letter typed | 1,200 | 3,000 |
| a cover that is ready | 63 | 110 |
| play all tracks, shuffled | 610 | 1,030 |
| close and open | 27,000 | 33,000 |

## Known limits

- **iOS was never built or run**, for lack of a Mac. The code in `ios/` and `native/ios.c` and the targets of `tool/build.sh` are there.
- **Android was only run in the emulator**, never on a real phone.
- **Scanning a folder that the user chose is slow on Android**, because the system is asked about every file. In the
  emulator, 20,000 tracks in 20,000 folders took 9 minutes, and 3 minutes when nothing was new.
- **DSD is converted to PCM on phones.** Only Linux with ALSA can send it unchanged.
- **`close` can block:** for about 0.2 seconds while music plays, and for up to 1.5 seconds when the sound server hangs.
- **After a pause the Android app stays a foreground service for 10 minutes**, so that a headset can resume the music.

## Files

| Path | Content |
|---|---|
| `lib/sotto.dart`, `lib/src/` | the API. `sotto_h.dart` is generated from `sotto.h` by `tool/generate.dart` |
| `lib/flutter.dart` | `CoverImage` and `Phone` |
| `native/sotto_dart.c` | passes messages from the threads of the library to the isolate |
| `native/android.c`, `android/` | folders of other apps, keystore, media session, audio focus, notification |
| `native/ios.c`, `ios/` | the same for iOS |

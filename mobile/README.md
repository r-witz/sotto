# Sotto for phones

The Android and iOS app of Sotto, a calm player for your own music. It is written in Flutter. Everything about music (reading files, sorting, playing,
servers) is in the library `../backend`, which this app uses through `../backend/bindings/dart`. Colours, sizes, texts and icons come from
`../design/shared`.

- **Android** runs, so far only in the emulator.
- **iOS** is prepared but was never built, because that needs a Mac. See [iOS](#ios).
- **Linux** is only for work on the interface. It is not shipped.

## Build and run

You need Flutter 3.47, and for Android its SDK. The library has to be built once: see `../backend/bindings/dart/README.md`.

```sh
flutter run -d linux -t lib/main_lab.dart      # needs SOTTO_DATA=/some/folder, see lib/main_lab.dart
flutter run --profile                          # on a phone or an emulator
```

## Test

```sh
flutter analyze
flutter test                                   # makes its own music, and plays it without sound
flutter test --update-goldens test/screens_test.dart
```

`screens_test.dart` compares the screens with `test/goldens`, at 390 x 844 and 360 x 740, dark, light and with large text. Look at every picture that changed
before you commit it. `walk_test.dart` goes back, changes tabs, searches, and checks that nothing is drawn while nothing changes.

The frames can only be measured in profile mode, with a library that is already there:

```sh
flutter build linux --profile -t integration_test/frames_test.dart
SOTTO_DATA=/some/copy build/linux/x64/profile/bundle/sotto_app
flutter drive --profile --driver=test_driver/integration_test.dart --target=integration_test/frames_test.dart   # on a phone, after choosing a folder in the app
```

## Release

**Android.** Make a key once with `keytool -genkeypair -v -keystore sotto.jks -alias sotto -keyalg RSA -keysize 4096 -validity 10000`, and keep it outside this folder.
Write `android/key.properties`, which git ignores:

```
storeFile=/path/to/sotto.jks
storePassword=...
keyAlias=sotto
keyPassword=...
```

```sh
flutter build appbundle --release --obfuscate --split-debug-info=build/symbols   # for a store
flutter build apk --release --obfuscate --split-debug-info=build/symbols         # to install directly
```

Without `key.properties` a release is signed with the debug key of this computer, for tests only. Publish release builds only: the others contain paths of this
computer. To check that a build has none, run in `../backend/bindings/dart`:

```sh
SOTTO_SHIPPED=/path/to/folder/of/the/apk dart test test/private_test.dart
```

**iOS.** Choose your team in Xcode, which keeps the key in the keychain, then `flutter build ipa --release`.

## iOS

Ready: name, app id `app.sotto.player`, icons (light, dark, tinted), launch screen in both themes, music in the background, the question before the local
network is used. To do on a Mac:

1. Give `../backend/bindings/dart/tool/build.sh` a target for iOS (device and simulator), and build the pod of the binding for the first time.
2. Choose a team and run on a real iPhone.
3. Check: choosing a folder and finding it again after a restart, playing with the screen locked, the lock screen, headphones, a call.
4. Check: swiping back, the full player under the finger, the bounce of lists, VoiceOver, large text, Reduce Motion.
5. Measure scrolling at 120 Hz. `CADisableMinimumFrameDurationOnPhone` is set in `Info.plist`.

## Where things are

| Folder | Content |
|---|---|
| `lib/app` | the shell: tabs with a history each, page changes, the back gesture |
| `lib/pages` | one file per page. A new page needs a place in `app/place.dart` and a line in `pages/pages.dart` |
| `lib/home` | the parts of Home: pins, recent, sections, and how they are arranged |
| `lib/player` | the small player, now playing, up next, lyrics, outputs |
| `lib/settings`, `lib/sign_in` | the settings, folders, and signing in to a server |
| `lib/menus` | the menus of tracks and of everything else |
| `lib/widgets` | building blocks: buttons, covers, tiles, rows, slider, segments, switch, sheets, messages |
| `lib/backdrop` | the background made of the cover, and the glass that shows it |
| `lib/music` | the state: what plays, colours, one timer for everything that moves |
| `lib/design` | type, motion and shadows in the terms of Flutter |
| `lib/shared`, `assets/shared` | generated from `../design/shared`. Never change them here |

Rules that keep it fast and calm:

- **No live blur.** A backdrop is one picture, made once per cover and theme. Glass (`Frost`) draws the same part of that picture again.
- **Nothing runs by itself.** What moves while music plays asks `Beat`, which stops when the music pauses or nobody can see the app.
- **Ask, do not keep.** `Ask` reads a list from the library, and reads it again after the events that concern it.
- **Press, not GestureDetector.** Every button is a `Press`, so it reacts in the next frame and has a name for screen readers.
- **Titles are a `Heading`.** A screen reader jumps from one to the next, and begins at the title of a page that opens.
- **One stop for Tab.** Grids, lists and rows of choices stand in a `OneStop`: Tab passes them at once, and the arrow keys move inside.
- **Text grows.** Heights with text in them come from `scaled`, and names are `Words.title`, which gives them a second line when the text is large.

## Licence

[GNU General Public License, version 3](../LICENSE)

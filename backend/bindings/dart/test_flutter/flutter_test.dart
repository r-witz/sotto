// Tests lib/flutter.dart with the real library and a mock of the platform channel. Run with: flutter test test_flutter
import 'dart:async';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/flutter.dart';

import '../test/world.dart';

void main() {
  final binding = TestWidgetsFlutterBinding.ensureInitialized();
  late Directory folder;
  setUpAll(() {
    folder = Directory.systemTemp.createTempSync('sotto_flutter');
    makeMusic('${folder.path}/music', albums: 40, tracks: 2, seconds: 1);
  });
  tearDownAll(() => folder.deleteSync(recursive: true));

  Future<int> colour(ui.Image image) async {
    final bytes = (await image.toByteData())!;
    final middle = (image.height ~/ 2 * image.width + image.width ~/ 2) * 4;
    return bytes.getUint32(middle) >> 8;
  }

  testWidgets('a cover comes by itself, and at once the second time', (tester) async {
    await tester.runAsync(() async {
      final s = await openLibrary('${folder.path}/covers', '${folder.path}/music');
      final album = s.albums().firstWhere((a) => a.title == 'Album 3'), key = CoverImage(s, album.cover, 50);
      Future<ui.Image> load() {
        final done = Completer<ui.Image>();
        key.resolve(ImageConfiguration.empty).addListener(ImageStreamListener((info, now) => done.complete(info.image)));
        return done.future;
      }

      final image = await load().timeout(const Duration(seconds: 10));
      expect((image.width, image.height), (50, 50));
      final got = await colour(image), wanted = colourOf(3);
      for (final shift in [0, 8, 16]) {
        expect((got >> shift & 255) - (wanted >> shift & 255), inInclusiveRange(-3, 3));
      }
      imageCache
        ..clear()
        ..clearLiveImages();
      var sync = false;
      CoverImage(s, album.cover, 50).resolve(ImageConfiguration.empty).addListener(ImageStreamListener((_, now) => sync = now));
      expect(sync, ui.ImageFilter.isShaderFilterSupported); // with Impeller
      await load().timeout(const Duration(seconds: 10));
      s.close();
    });
  });

  testWidgets('what was scrolled past is forgotten, and asked for again when it is seen again', (tester) async {
    await tester.runAsync(() async {
      final s = await openLibrary('${folder.path}/past', '${folder.path}/music');
      imageCache
        ..clear()
        ..clearLiveImages();
      final all = s.albums().toList(), seen = <int>{};
      final streams = [
        for (final a in all)
          () {
            final stream = CoverImage(s, a.cover, 300).resolve(ImageConfiguration.empty);
            final listener = ImageStreamListener((_, _) => seen.add(a.cover));
            stream.addListener(listener);
            return (stream, listener);
          }(),
      ];
      for (final (stream, listener) in streams.skip(1)) {
        stream.removeListener(listener);
      }
      for (var i = 0; i < 1000 && !(seen.contains(all.first.cover) && imageCache.pendingImageCount == 0); i++) {
        await Future<void>.delayed(const Duration(milliseconds: 10));
      }
      expect(seen, {all.first.cover});
      expect(imageCache.pendingImageCount, 0);
      final again = Completer<void>();
      CoverImage(s, all.last.cover, 300).resolve(ImageConfiguration.empty).addListener(ImageStreamListener((_, _) => again.complete()));
      await again.future.timeout(const Duration(seconds: 10));
      s.close();
    });
  });

  testWidgets('another picture in the folder is seen after a scan', (tester) async {
    await tester.runAsync(() async {
      final music = '${folder.path}/changing';
      makeMusic(music, albums: 2, tracks: 1, seconds: 1);
      final s = await openLibrary('${folder.path}/changed', music);
      Future<int> seen() async {
        final done = Completer<ui.Image>(), cover = s.albums().firstWhere((a) => a.title == 'Album 1').cover;
        CoverImage(s, cover, 50).resolve(ImageConfiguration.empty).addListener(ImageStreamListener((info, _) => done.complete(info.image)));
        return colour(await done.future.timeout(const Duration(seconds: 10)));
      }

      final before = await seen();
      expect(await seen(), before);
      final other = CoverImage(s, s.albums().firstWhere((a) => a.title == 'Album 0').cover, 50);
      File('$music/${names[1]}/Album 1/cover.bmp')
        ..writeAsBytesSync(picture(80, 0x20e040))
        ..setLastModifiedSync(DateTime.now().add(const Duration(minutes: 1)));
      s.scan();
      await until(s, () => s.scanState.running);
      await until(s, () => !s.scanState.running);
      await Future<void>.delayed(const Duration(milliseconds: 200)); // the last event
      expect([for (final a in s.albums().where((a) => a.title != 'Album 1')) CoverImage(s, a.cover, 50)], [other]);
      final after = await seen();
      expect(
        [
          for (final shift in [16, 8, 0]) after >> shift & 255,
        ],
        [closeTo(0x20, 4), closeTo(0xe0, 4), closeTo(0x40, 4)],
      );
      s.close();
    });
  });

  testWidgets('a scan that finds nothing new loads no cover again', (tester) async {
    await tester.runAsync(() async {
      final s = await openLibrary('${folder.path}/same', '${folder.path}/music'), seen = <EventType>[];
      await Future<void>.delayed(const Duration(milliseconds: 200));
      final keys = [for (final a in s.albums()) CoverImage(s, a.cover, 50)];
      s.events.listen((e) => seen.add(e.type));
      for (final thorough in [false, true]) {
        s.scan(thorough: thorough);
        await until(s, () => s.scanState.running);
        await until(s, () => !s.scanState.running);
        await Future<void>.delayed(const Duration(milliseconds: 200));
      }
      expect(seen, contains(EventType.scan));
      expect(seen, isNot(contains(EventType.covers)));
      expect([for (final a in s.albums()) CoverImage(s, a.cover, 50)], keys);
      s.close();
    });
  });

  testWidgets('no such cover is an error of the image', (tester) async {
    await tester.runAsync(() async {
      final s = await openLibrary('${folder.path}/none', '${folder.path}/music'), failed = Completer<Object>();
      CoverImage(
        s,
        999999,
        50,
      ).resolve(ImageConfiguration.empty).addListener(ImageStreamListener((_, _) => failed.complete('an image'), onError: (e, _) => failed.complete(e)));
      expect(await failed.future.timeout(const Duration(seconds: 10)), isA<SottoException>());
      s.close();
    });
  });

  testWidgets('the phone is told what plays, and when it ends', (tester) async {
    final told = <Map<Object?, Object?>>[], calls = <String>[];
    binding.defaultBinaryMessenger.setMockMethodCallHandler(const MethodChannel('app.sotto'), (call) async {
      calls.add(call.method);
      if (call.method == 'show') told.add(call.arguments as Map<Object?, Object?>);
      return call.method == 'prepare' ? {'data': '${folder.path}/phone', 'cache': '${folder.path}/phone/cache', 'device': 'Téléphone'} : null;
    });
    await tester.runAsync(() async {
      final s = await Phone.open(channel: 'Playback', silent: true);
      expect(calls, ['prepare', 'opened']); // nothing plays, so nothing is shown
      s.use(SourceType.local);
      await until(s, () => s.source.type == SourceType.local);
      s.addFolder('${folder.path}/music');
      await until(s, () => s.tracks().length == 80 && !s.scanState.running);
      s.play(s.albums()[0]);
      Future<void> wait(bool Function() now) async {
        for (var i = 0; !now(); i++) {
          if (i > 500) fail('waited in vain: $told');
          await Future<void>.delayed(const Duration(milliseconds: 10));
        }
      }

      await wait(() => told.isNotEmpty && told.last['cover'] != null && told.last['playing'] == true);
      final now = told.last, track = s.track(s.player.track)!;
      expect(now['title'], track.title);
      expect(now['artist'], track.artistName);
      expect(now['album'], track.albumTitle);
      expect(now['channel'], 'Playback');
      expect(File(now['cover']! as String).existsSync(), true);
      s.setPlaying(false);
      await wait(() => told.last['playing'] == false);
      final n = told.length;
      await Future<void>.delayed(const Duration(milliseconds: 500));
      expect(told.length, n); // nothing changed, so nothing is sent
      s.close();
      await wait(() => calls.last == 'hide');
    });
  });
}

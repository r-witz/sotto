// Closing a library at any moment: while events arrive, together with its isolate, and a thousand times in a row.
import 'dart:async';
import 'dart:ffi';
import 'dart:io';
import 'dart:isolate';
import 'dart:math';

import 'package:ffi/ffi.dart';
import 'package:sotto/sotto.dart';
import 'package:sotto/src/native.dart';
import 'package:test/test.dart';

import 'world.dart';

int count(String folder) => Directory(folder).listSync().length;

/// Opens a library, scans and plays for some milliseconds, then ends the isolate without closing it.
Future<void> leave((SendPort, String, String, int) m) async {
  final (port, data, music, ms) = m;
  final s = Sotto.open(dataFolder: data, silent: true);
  if (s.source.type == SourceType.none) {
    s.use(SourceType.local);
    s.addFolder(music);
  } else {
    s.scan(thorough: true);
  }
  s.events.listen((e) {
    if (e.type == EventType.library && s.albums().isNotEmpty) {
      s.play(Item.everything, shuffle: true);
      for (final a in s.albums()) {
        s.cover(a.cover, 100)?.free();
      }
    }
  });
  await Future<void>.delayed(Duration(milliseconds: ms));
  Isolate.exit(port, s.tracks().length);
}

/// Calls the methods that write their arguments to native memory before they call C.
void useClosed(Sotto s, Rows<Item> mixed) {
  for (final use in <void Function()>[
    () => mixed[0],
    () => s.equaliser = List.filled(10, 1),
    () => s.sound = (sameVolume: true, crossfade: Duration.zero, quality: 320, qualityMobile: 320, direct: true),
    () => s.homeOrder = [for (final section in Section.values.take(4)) (section, true)],
    () => s.cover(1, 48),
    () => s.lyrics(1),
    () => s.source,
  ]) {
    expect(use, throwsStateError);
  }
}

void main() {
  final base = Directory.systemTemp.createTempSync('sotto_closing'), music = '${base.path}/music';
  setUpAll(() => makeMusic(music, tracks: 3));
  tearDownAll(() => base.deleteSync(recursive: true));

  test('while events are on their way', () async {
    final random = Random(1);
    for (var i = 0; i < 150; i++) {
      final s = Sotto.open(dataFolder: '${base.path}/way${i % 5}', silent: true);
      var after = 0;
      s.events.listen((e) {
        if (s.isClosed) after++;
        s.albums().map((a) => a.title).join();
        if (random.nextInt(12) == 0) s.close(); // from inside of an event
      });
      if (s.source.type == SourceType.none) s.use(SourceType.local);
      s.addFolder(music);
      if (s.source.type == SourceType.local) s.scan(thorough: true);
      for (final a in s.albums()) {
        s.cover(a.cover, 50 + i);
      }
      if (i.isEven) await Future<void>.delayed(Duration(microseconds: random.nextInt(20000)));
      if (!s.isClosed && s.albums().isNotEmpty) s.play(Item.everything);
      s.close();
      await Future<void>.delayed(Duration.zero);
      expect(after, 0);
    }
  });

  test('after it nothing writes to memory that was given back', () async {
    for (var i = 0; i < 20; i++) {
      final s = await openLibrary('${base.path}/memory', music), all = s.albums();
      s.pin(all[0], true);
      final pins = s.pins;
      expect(pins.length, 1);
      s.close();
      // malloc hands out the freed memory again, so one of these blocks is likely to cover it.
      final size = sizeOf<sotto_dart>(), blocks = [for (var k = 0; k < 40; k++) malloc<Uint8>(size)..asTypedList(size).fillRange(0, size, 0xaa)];
      useClosed(s, pins);
      for (final block in blocks) {
        expect(block.asTypedList(size).every((b) => b == 0xaa), true, reason: 'round $i');
        malloc.free(block);
      }
    }
  });

  test('with its isolate, as in a hot restart', () async {
    final data = '${base.path}/restart';
    for (var i = 0; i < 40; i++) {
      final port = ReceivePort(), over = ReceivePort();
      await Isolate.spawn(leave, (port.sendPort, data, music, i * 3), onExit: over.sendPort);
      await port.first;
      // An isolate reports its end before its finalizers have run.
      for (var tries = 0; ; tries++) {
        try {
          Sotto.open(dataFolder: data, silent: true).close();
          break;
        } on SottoException catch (e) {
          expect((e.problem, tries < 500), (Problem.inUse, true));
          await Future<void>.delayed(const Duration(milliseconds: 2));
        }
      }
      over.close();
    }
    final s = Sotto.open(dataFolder: data, silent: true);
    expect(s.albums(), hasLength(6));
    s.close();
  });

  test('many isolates at once, each with its own', () async {
    final found = await Future.wait([
      for (var i = 0; i < 12; i++)
        Isolate.run(() async {
          final s = await openLibrary('${base.path}/isolate$i', music);
          for (var k = 0; k < 20; k++) {
            s.like(s.tracks()[k % 18], k.isEven);
            await Future<void>.delayed(Duration.zero);
          }
          final n = s.tracks().length;
          s.close();
          return n;
        }),
    ]);
    expect(found, List.filled(12, 18));
  });

  test('a thousand times, and nothing stays behind', () async {
    final data = '${base.path}/thousand';
    (await openLibrary(data, music)).close();
    Future<(int, int, int)> now() async {
      await Future<void>.delayed(const Duration(milliseconds: 50));
      return (ProcessInfo.currentRss, count('/proc/self/fd'), count('/proc/self/task'));
    }

    late (int, int, int) before;
    for (var i = 0; i < 1000; i++) {
      if (i == 200) before = await now();
      final s = Sotto.open(dataFolder: data, silent: true);
      expect(s.tracks()[0].title, isNotEmpty);
      s.close();
      if (i % 50 == 0) await Future<void>.delayed(Duration.zero);
    }
    final after = await now();
    printOnFailure('$before $after');
    expect(after.$2, lessThanOrEqualTo(before.$2 + 2));
    expect(after.$3, lessThanOrEqualTo(before.$3 + 4)); // threads of Dart come and go
    expect(after.$1 - before.$1, lessThan(16 << 20));
    stdout.writeln('open and close: memory ${(after.$1 - before.$1) >> 10} KB more after 800, ${after.$2 - before.$2} files, ${after.$3 - before.$3} threads');
  }, testOn: 'linux');
}

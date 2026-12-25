// Measures the calls that an app makes while it draws, in processor cycles.
//   taskset -c 2 dart run bench/calls.dart DATA MUSIC
// MUSIC is a folder of music, for example from bench/make.dart. DATA is an empty folder for its library, which is kept for the next run.
import 'dart:io';

import 'package:sotto/sotto.dart';
import 'package:sotto/src/sotto_h.dart';

import '../test/world.dart';
import 'cycles.dart';

Future<void> main(List<String> arguments) async {
  (await openLibrary(arguments[0], arguments[1])).close();
  final watch = Stopwatch()..start();
  var s = Sotto.open(dataFolder: arguments[0], silent: true);
  final open = watch.elapsedMicroseconds, list = s.albums(sort: Sort.name), n = list.length;
  final asked = watch.elapsedMicroseconds;
  for (var i = 0; i < 20; i++) {
    list[i].title;
  }
  print('$n albums, ${s.tracks().length} tracks. Opened in $open us, the list in ${asked - open}, 20 rows in ${watch.elapsedMicroseconds - asked}');
  await Future<void>.delayed(const Duration(milliseconds: 500));

  final tracks = s.tracks(sort: Sort.name);
  const typed = ['r', 'ri', 'riv', 'rive', 'river', 'river g', 'river glass', 'rivre'];
  print('${'thousands of cycles'.padRight(44)}${'middle'.padLeft(10)}${'99 of 100'.padLeft(10)}${'most'.padLeft(10)}');
  show(
    measure({
      'nothing: sotto_now': (_) => sotto_now(),
      'player': (_) => s.player,
      'albums(), by name': (_) => s.albums(sort: Sort.name),
      'tracks(), by name': (_) => s.tracks(sort: Sort.name),
      'albums(find: river)': (_) => s.albums(find: 'river'),
      '32 rows never seen: albums': (i) => list[i * 32 % n],
      '32 rows never seen: tracks': (i) => tracks[i * 32 % tracks.length],
      '32 rows seen before, after a change': (i) {
        s.undo(0);
        list[0];
      },
      'a row in memory': (_) => list[1],
      'home, four sections': (_) => [for (var k = 0; k < 4; k++) s.home(Section.values[k], 7)],
      'search, a letter more': (i) => s.search(typed[i % typed.length], limit: 8),
      'like': (i) => s.like(tracks[i], true),
      'cover asked for': (i) => s.cover(list[i].cover, 300)?.free(),
    }),
  );
  s.play(Item.everything, shuffle: true);
  s.setPlaying(false);
  await Future<void>.delayed(const Duration(milliseconds: 200));
  show(
    measure(
      {'play all, mixed': (_) => s.play(Item.everything, shuffle: true), 'what that leaves to the next call': (_) => s.player, 'queue of all': (_) => s.queue},
      times: 50,
      warm: 5,
    ),
  );
  show(
    measure(
      {
        'close and open': (_) {
          s.close();
          s = Sotto.open(dataFolder: arguments[0], silent: true);
        },
      },
      times: 50,
      warm: 5,
    ),
  );
  s.close();
  exit(0);
}

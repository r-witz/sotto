// Fuzzer: calls every method in random order, with invalid ids, positions, texts and outdated lists, while the library scans, plays, changes its
// source, closes and opens again. It must not crash or throw anything but the documented errors, and lists must hold what they promise.
//   dart run bench/fuzz.dart FOLDER SECONDS [SEED]
import 'dart:async';
import 'dart:io';
import 'dart:math';

import 'package:sotto/sotto.dart';

import '../test/world.dart';

late Random r;
late Sotto s;
int calls = 0, refused = 0, closed = 0, stale = 0;

final nothing = String.fromCharCode(0), half = String.fromCharCode(0xd800); // half of a surrogate pair
final texts = ['', 'a', 'song', 'Björk', '坂本', '🎹', '${nothing}x', '%', '../..', ' ', 'album 1 of', half];
String text() => r.nextInt(20) == 0 ? String.fromCharCodes([for (var i = 0; i < 3000; i++) r.nextInt(0x3000)]) : one(texts);
int number() => switch (r.nextInt(8)) {
  0 => 0,
  1 => 0xffffffff,
  2 => r.nextInt(1 << 32),
  3 => 100000,
  _ => 1 + r.nextInt(80),
};
T one<T>(List<T> of) => of[r.nextInt(of.length)];
Item item() => Item(one(Kind.values), number());

/// Older lists, with the source they came from. They must keep working, or throw because their source is no longer in use.
final lists = <(int, Rows<Item>)>[], pictures = <Picture>[];
int sources = 0;

void keep(Rows<Item> rows) {
  if (lists.length < 30) {
    lists.add((sources, rows));
  } else {
    lists[r.nextInt(30)] = (sources, rows);
  }
}

void look() {
  if (lists.isEmpty) return;
  final (since, rows) = one(lists);
  if (rows.isEmpty) return;
  final i = r.nextInt(rows.length);
  try {
    final row = rows[i];
    if (row.id != rows.ids[i] && row.exists) throw 'row $i is ${row.id}, not ${rows.ids[i]}';
    if (row is Track && row.exists && row.title.isEmpty) throw 'a track without a title';
    if (row is Album && row.exists && row.tracks == 0) throw 'an empty album';
  } on StateError {
    stale++;
    if (since == sources && !s.isClosed) throw 'a list of now is refused';
  }
}

final actions = <void Function()>[
  look,
  look,
  look,
  look,
  look,
  look,
  () => keep(s.tracks(of: item(), sort: one(Sort.values), filter: one(Filter.values), find: text())),
  () => keep(s.albums(of: item(), sort: one(Sort.values), filter: one(Filter.values), find: text())),
  () => keep(s.tracks()),
  () => keep(s.albums()),
  () => keep(s.artists(sort: one(Sort.values))),
  () => keep(s.playlists()),
  () => keep(s.home(one(Section.values), number())),
  () => keep(s.recent(number())),
  () => keep(s.pins),
  () => keep(s.genres()),
  () => keep(s.decades()),
  () => keep(s.mostPlayed(number(), number())),
  () => keep(s.similarAlbums(number(), number())),
  () {
    final typed = text(), found = s.search(typed, limit: r.nextInt(60));
    keep(found.tracks);
    keep(found.lyrics);
    if (found.lines.length != found.lyrics.length) throw 'lines';
    if (found.tracks.isNotEmpty) Sotto.highlight(found.tracks.first.title, typed);
  },
  () => s.like(item(), r.nextBool()),
  () => s.undo(number()),
  () => s.undo(s.like(Item(Kind.track, number()), true)),
  () => s.newPlaylist(text()),
  () => s.addToPlaylist(number(), item()),
  () => s.removeFromPlaylist(number(), number(), number()),
  () => s.moveInPlaylist(number(), number(), number()),
  () => s.renamePlaylist(number(), text()),
  () => s.deletePlaylist(number()),
  () => s.pin(item(), r.nextBool()),
  () => s.movePin(number(), number()),
  () => s.setNote(text(), r.nextBool() ? text() : null),
  () => s.note(text()),
  () => s.play(item(), start: r.nextBool() ? null : number(), shuffle: r.nextBool()),
  () {
    final (since, rows) = lists.isEmpty ? (sources, s.tracks()) : one(lists);
    if (rows is! Rows<Track>) return;
    try {
      s.playTracks(rows, start: number(), shuffle: r.nextBool(), from: item());
    } on StateError {
      if (since == sources) rethrow;
      stale++;
    }
  },
  () => s.playNext(item()),
  () => s.playLast(item()),
  () => s.setPlaying(r.nextBool()),
  () => s.next(),
  () => s.previous(),
  () => s.seek(Duration(milliseconds: number())),
  () => s.setRepeat(one(Repeat.values)),
  () => s.setShuffle(r.nextBool()),
  () {
    final p = s.player, at = Sotto.positionOf(p);
    if (at < Duration.zero || at > p.length) throw 'position $at of ${p.length}';
  },
  () {
    final q = s.queue;
    keep(q.tracks);
    if (q.entries.length != q.tracks.length || q.current > q.tracks.length) throw 'queue';
    if (q.entries.isNotEmpty) one([s.queueGo, s.queueRemove, (int e) => s.queueMove(e, one(q.entries))])(one(q.entries));
  },
  () => s.queueClear(),
  () => s.setVolume(one([0, 0.5, 1, -1, 2, double.nan, double.infinity])),
  () => s.setMuted(r.nextBool()),
  () => s.outputs,
  () => s.path,
  () => s.equaliser = [for (final _ in s.equaliser) r.nextDouble() * 24 - 12],
  () => s.sound = s.sound,
  () {
    final p = s.cover(number(), one([0, 1, 48, 300, 5000]));
    if (p != null) pictures.add(p);
  },
  () {
    if (pictures.isEmpty) return;
    final p = pictures.removeAt(r.nextInt(pictures.length));
    p.read((rgba) => rgba.length == p.width * p.height * 4 && rgba.last == 255 ? 0 : throw 'picture');
    if (r.nextBool()) p.free(); // otherwise the garbage collector frees it
  },
  () => s.look(number(), light: r.nextBool()),
  () => s.coverFile(number(), 64),
  () => s.lyrics(number()),
  () => s.trackPath(number()),
  () => s.row(item()),
  () => s.scan(thorough: r.nextBool()),
  () => s.scanState,
  () => s.downloadState(item()),
  () => s.download(item(), r.nextBool()),
  () => s.rest(),
];
final rare = <void Function()>[
  () => s.use(one([SourceType.none, SourceType.local, SourceType.navidrome])),
  () => s.addFolder(text()),
  () => s.signIn(SourceType.navidrome, address: one(['http://127.0.0.1:9', '', 'x y']), user: text(), password: text()),
  () => s.cancelSignIn(),
  () => s.signOut(one(SourceType.values)),
  () => s.close(),
];

Future<void> main(List<String> arguments) async {
  final folder = arguments[0], end = DateTime.now().add(Duration(seconds: int.parse(arguments[1])));
  var seed = arguments.length > 2 ? int.parse(arguments[2]) : DateTime.now().millisecondsSinceEpoch;
  if (!Directory('$folder/music').existsSync()) makeMusic('$folder/music', albums: 12, tracks: 4, seconds: 0.5);
  var rounds = 0;
  for (; DateTime.now().isBefore(end); seed++, rounds++) {
    r = Random(seed);
    File('$folder/seed').writeAsStringSync('$seed'); // to repeat the round after a crash
    void check(void Function() what) {
      calls++;
      try {
        what();
      } on SottoException {
        refused++;
      } on RangeError {
        refused++;
      } on ArgumentError {
        refused++;
      } on StateError {
        if (!s.isClosed) rethrow;
        closed++;
      }
    }

    try {
      if (r.nextInt(20) == 0 && Directory('$folder/data').existsSync()) Directory('$folder/data').deleteSync(recursive: true);
      s = Sotto.open(dataFolder: '$folder/data', silent: true);
      sources++;
      if (s.source.type == SourceType.none) s.use(SourceType.local);
      if (!s.folders.contains('$folder/music')) s.addFolder('$folder/music');
      s.events.listen((e) {
        if (e.type == EventType.source) sources++;
        if (!s.isClosed && r.nextInt(4) == 0) check(one(actions));
      });
      final n = r.nextInt(1500);
      for (var i = 0; i < n; i++) {
        check(r.nextInt(300) == 0 ? one(rare) : one(actions));
        if (r.nextInt(20) == 0) await Future<void>.delayed(Duration(milliseconds: r.nextInt(3)));
      }
      s.close();
      for (var i = 0; i < 20; i++) {
        check(one(actions));
      }
    } on Object catch (e, at) {
      stderr.writeln('SEED $seed: $e\n$at');
      exit(1);
    }
  }
  stdout.writeln('$rounds rounds, $calls calls, $refused refused, $closed after closing, $stale old lists said so; last seed ${seed - 1}');
  exit(0);
}

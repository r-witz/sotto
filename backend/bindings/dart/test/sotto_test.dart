// The binding from end to end: lists, changes, search, player, pictures and settings on a small generated library.
import 'dart:async';
import 'dart:io';

import 'package:sotto/sotto.dart';
import 'package:test/test.dart';

import 'world.dart';

Matcher fails(Problem problem) => throwsA(isA<SottoException>().having((e) => e.problem, 'problem', problem));

void main() {
  final base = Directory.systemTemp.createTempSync('sotto_test'), music = '${base.path}/music';
  var folders = 0;
  String data() => '${base.path}/data${folders++}';
  late Sotto s;
  setUpAll(() async {
    makeMusic(music);
    s = await openLibrary(data(), music);
  });
  tearDownAll(() {
    s.close();
    base.deleteSync(recursive: true);
  });
  Future<T> ready<T>(T? Function() ask) async {
    T? answer;
    await until(s, () => (answer = ask()) != null);
    return answer as T;
  }

  test('lists and rows', () {
    expect(s.scanState.unreadable, 0);
    expect(s.tracks(), hasLength(30));
    final albums = s.albums(sort: Sort.name);
    expect([for (final a in albums) a.title], [for (var i = 0; i < 6; i++) 'Album $i']);
    expect([for (final a in albums) a.artistName], [...names, names[0]]);
    expect(albums[3].length, const Duration(seconds: 10));
    expect(albums[3].year, 1983);
    expect(albums.any((a) => a.severalArtists), isFalse);
    final tracks = s.tracks(of: albums[1]);
    expect([for (final t in tracks) t.title], [for (var i = 1; i <= 5; i++) 'Song $i of 1']);
    final t = tracks.first;
    expect((t.artistName, t.albumTitle, t.number, t.year, t.kind), ('坂本龍一', 'Album 1', 1, 1981, Kind.track));
    expect(t.format, (codec: Codec.pcm, rate: 8000, bits: 16, channels: 1, kbps: t.format.kbps, lossless: true));
    expect(s.trackPath(t.id), '$music/坂本龍一/Album 1/01 🎵.wav');
    expect(s.track(t.id)!.title, t.title);
    expect(s.artists(sort: Sort.name).map((a) => a.name), unorderedEquals(names));
    expect(s.marks(albums, Sort.name), [(index: 0, value: 'A'.codeUnitAt(0))]);
    expect(s.marks(s.albums(sort: Sort.year), Sort.year).first, (index: 0, value: 1985));
    expect(s.albums(of: s.artists().firstWhere((a) => a.name == 'Björk')), hasLength(2));
    expect(s.albums(find: 'bjork'), hasLength(2));
    expect(s.genres().single.albums, 6);
    expect(s.decades().single.name, '1980s');
    expect(s.tracks(of: const Item(Kind.album, 999999)), isEmpty);
    expect(s.track(999999), isNull);
    expect(() => albums[6], throwsRangeError);
    expect(() => albums[-1], throwsRangeError);
    expect(() => albums.add(albums[0]), throwsUnsupportedError);
    expect(() => albums.ids[0] = 1, throwsUnsupportedError);
  });

  test('more rows than are kept at once', () async {
    final many = '${base.path}/many';
    Directory(many).createSync();
    for (var i = 0; i < 700; i++) {
      File('$many/$i.wav').writeAsBytesSync(song({'TIT2': 'T${'$i'.padLeft(4, '0')}'}, seconds: 0.1));
    }
    final s = await openLibrary(data(), many), rows = s.tracks(sort: Sort.name);
    for (final order in [Iterable<int>.generate(700), Iterable<int>.generate(700, (i) => 699 - i), Iterable<int>.generate(700, (i) => i * 331 % 700)]) {
      for (final i in order) {
        expect(rows[i].title, 'T${'$i'.padLeft(4, '0')}');
      }
    }
    s.close();
  });

  test('changes are seen in lists from before, and undone', () async {
    final list = s.tracks(sort: Sort.name), t = list[4];
    expect(t.liked, false);
    final change = s.like(t, true);
    expect(change, isNot(0));
    expect(list[4].liked, true);
    expect(s.tracks(of: Item.liked).single, t);
    expect(s.undo(change), true);
    expect(list[4].liked, false);
    expect(s.undo(change), false);

    final id = s.newPlaylist('Größe 🎧');
    expect(s.addToPlaylist(id, s.albums()[0]), isNot(0));
    expect(s.addToPlaylist(id, t), isNot(0));
    final p = s.playlist(id)!;
    expect((p.title, p.tracks, p.canEdit), ('Größe 🎧', 6, true));
    s.moveInPlaylist(id, 5, 0);
    expect(s.tracks(of: p).first, t);
    s.removeFromPlaylist(id, 0);
    expect(s.tracks(of: p), hasLength(5));
    s.renamePlaylist(id, 'Other');
    expect(s.playlists().firstWhere((e) => e.id == id).title, 'Other');
    expect(s.pin(p, true), isNot(0));
    expect(s.pins.single.title, 'Other');
    final gone = s.deletePlaylist(id);
    expect(s.playlist(id), isNull);
    expect(s.undo(gone), true);
    expect(s.playlist(id)!.tracks, 5);
    s.deletePlaylist(id);
    expect(() => s.newPlaylist('a\x00b'), throwsArgumentError);
  });

  test('search', () {
    final r = s.search('bjork');
    expect(s.row(r.best)!.title, 'Björk');
    expect(r.artists.first.name, 'Björk');
    expect(s.search('song 3 of 2').tracks.first.title, 'Song 3 of 2');
    final words = s.search('words of album 4');
    expect(words.lyrics.first.albumTitle, 'Album 4');
    expect(words.lines.first, (index: 0, text: 'words of album 4', time: const Duration(milliseconds: 500)));
    expect(words.lines, hasLength(words.lyrics.length));
    const text = '🎹 Sigur Rós – Ágætis';
    expect([for (final (a, b) in Sotto.highlight(text, 'ros')) text.substring(a, b)], ['Rós']);
    s.rememberSearch(r.artists.first);
    expect(s.recentSearches.single.title, 'Björk');
    s.forgetSearch(Item.nothing);
    expect(s.recentSearches, isEmpty);
  });

  test('the player', () async {
    final album = s.albums(sort: Sort.name)[2];
    s.play(album, start: 1);
    await until(s, () => s.player.track != 0 && s.player.playing);
    var p = s.player;
    expect(s.track(p.track)!.title, 'Song 2 of 2');
    expect(p.from, album);
    expect(DateTime.now().difference(s.recent(5).single.played!).inMinutes, 0);
    expect(s.row(s.albums(sort: Sort.name)[3])!.played, isNull);
    final q = s.queue;
    expect((q.tracks.length, q.current, q.entries.length), (5, 1, 5));
    expect([s.lengthOf(q.tracks), s.lengthOf(q.tracks, 2), s.lengthOf(q.tracks, 6)], [album.length, album.length * 0.6, Duration.zero]);
    s.seek(const Duration(milliseconds: 1000));
    await until(s, () => Sotto.positionOf(s.player) >= const Duration(milliseconds: 1000));
    s.setPlaying(false);
    await until(s, () => !s.player.playing);
    p = s.player;
    final at = Sotto.positionOf(p);
    await Future<void>.delayed(const Duration(milliseconds: 50));
    expect(Sotto.positionOf(p), at);
    s.setRepeat(Repeat.all);
    s.setVolume(0.5);
    expect((s.player.repeat, s.player.volume), (Repeat.all, 0.5));
    s.playTracks(s.tracks(sort: Sort.name), start: 3);
    expect(s.queue.tracks, hasLength(30));
    expect(s.undo(s.queueClear()), true);
    s.setPlaying(false);
    expect(() => s.play(const Item(Kind.album, 999999)), fails(Problem.notFound));
    expect(s.path.steps, isA<Set<PathStep>>());
  });

  test('covers, looks and lyrics', () async {
    final albums = s.albums(sort: Sort.name);
    for (final i in [0, 3]) {
      final p = await ready(() => s.cover(albums[i].cover, 40));
      expect((p.width, p.height), (40, 40));
      final (r, g, b) = p.read((c) => (c[0], c[1], c[2]));
      expect((r - (colourOf(i) >> 16)).abs() + (g - (colourOf(i) >> 8 & 255)).abs() + (b - (colourOf(i) & 255)).abs(), lessThan(12));
      p.free();
      p.free();
      expect(() => p.read((c) => c.length), throwsStateError);
    }
    expect(() => s.cover(0, 40), fails(Problem.notFound));
    expect(File(await ready(() => s.coverFile(albums[0].cover, 200))).lengthSync(), greaterThan(100));
    final look = await ready(() => s.look(albums[0].cover, light: false));
    expect(look.backdrop, hasLength(96 * 96 * 4));
    expect(look.backdrop.any((v) => v != 0), true);
    expect(s.look(0, light: true)!.fill, 0x0a0a0c);
    final track = s.tracks(of: albums[2]).first, words = await ready(() => s.lyrics(track.id));
    expect(words.lines, ['words of album 2', 'the end']);
    expect(words.times, const [Duration(milliseconds: 500), Duration(seconds: 1)]);
  });

  test('settings', () {
    s.setNote('theme', 'dark 🌙');
    expect((s.note('theme'), s.note('other')), ('dark 🌙', ''));
    s.setNote('theme', null);
    expect(s.note('theme'), '');
    const sound = (sameVolume: false, crossfade: Duration(seconds: 3), quality: 320, qualityMobile: 128, direct: true);
    s.sound = sound;
    expect(s.sound, sound);
    s.equaliser = [for (var i = 0; i < 10; i++) i - 5.0];
    expect(s.equaliser, [for (var i = 0; i < 10; i++) i - 5.0]);
    expect(() => s.equaliser = [1], throwsArgumentError);
    final order = [(Section.forgotten, true), (Section.added, false), (Section.playlists, true), (Section.unplayed, true)];
    s.homeOrder = order;
    expect(s.homeOrder, order);
    expect(s.outputs, isNotNull);
    expect(s.known(SourceType.plex), isNull);
    expect(() => s.use(SourceType.plex), fails(Problem.signIn));
  });

  test('DSD: the calls go through', () {
    s.setDsd('', Dsd.convert);
    expect(s.dsd(''), Dsd.convert);
    expect(() => s.setDsd('none such', Dsd.dop), fails(Problem.notFound));
  });

  test('DSD: an output that cannot do it says so', () async {
    final s = Sotto.open(dataFolder: data()); // not silent, because outputs are only listed then. Without music none is opened
    addTearDown(s.close);
    final wait = Stopwatch()..start();
    while (!s.outputs.first.isDefault && wait.elapsed < const Duration(seconds: 3)) {
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
    final chosen = s.outputs.first; // the output that the system chooses
    if (!chosen.isDefault || chosen.canDirect) return markTestSkipped('there is no output that goes through a mixer');
    expect(() => s.setDsd('', Dsd.dop), fails(Problem.notSupported));
    expect(s.dsd(''), Dsd.convert);
  });

  test('after a change of source, old lists say so', () async {
    final folder = data();
    var s = await openLibrary(folder, music);
    s.close();
    s = Sotto.open(dataFolder: folder, silent: true); // the library is there right away
    expect(s.tracks(), hasLength(30));
    s.close();

    // The change from no source to local files counts too.
    s = Sotto.open(dataFolder: data(), silent: true);
    final old = s.tracks(of: Item.liked), before = s.playlists(), kept = before[0];
    s.use(SourceType.local);
    await s.events.firstWhere((e) => e.type == EventType.source);
    expect(() => before[0], throwsStateError);
    expect(() => s.playTracks(old), throwsStateError);
    expect(kept.kind, Kind.playlist);
    expect(s.playlists()[0].id, Item.liked.id);
    s.close();
  });

  test('after close everything is a clear error', () async {
    final s = await openLibrary(data(), music), list = s.tracks(), first = list[0], cover = first.cover;
    var over = false;
    s.events.listen(null, onDone: () => over = true);
    s.close();
    s.close();
    expect(s.isClosed, true);
    expect(first.title, isNotEmpty);
    for (final use in <void Function()>[
      () => list[0], () => list[29], s.tracks, () => s.player, () => s.setPlaying(true), () => s.cover(cover, 40), //
      () => s.queue, () => s.search('a'), () => s.note('a'), s.rest, () => s.folders, () => s.playTracks(list), () => s.sound,
    ]) {
      expect(use, throwsA(isA<StateError>().having((e) => e.message, 'message', contains('closed'))));
    }
    await Future<void>.delayed(Duration.zero);
    expect(over, true);
  });

  test('a folder is open once', () {
    final folder = data(), s = Sotto.open(dataFolder: folder, silent: true);
    expect(() => Sotto.open(dataFolder: folder, silent: true), fails(Problem.inUse));
    s.close();
    Sotto.open(dataFolder: folder, silent: true).close();
    expect(() => Sotto.open(dataFolder: '/proc/none', silent: true), throwsA(isA<SottoException>()));
  });
}

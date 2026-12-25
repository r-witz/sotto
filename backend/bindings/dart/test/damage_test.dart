// The stored library is damaged, for example after a disk failure. Likes and playlists must come back, and the music through a scan that starts by
// itself.
import 'dart:io';
import 'dart:math';

import 'package:sotto/sotto.dart';
import 'package:test/test.dart';

import 'world.dart';

void main() {
  late Directory folder;
  setUp(() => folder = Directory.systemTemp.createTempSync('sotto_damage'));
  tearDown(() => folder.deleteSync(recursive: true));

  final random = Random(7);
  final damages = <String, void Function(File)>{
    'its first bytes are others': (f) => f.writeAsBytesSync(f.readAsBytesSync()..fillRange(0, min(64, f.lengthSync()), 0xa5)),
    'zeros in its middle': (f) => f.writeAsBytesSync(f.readAsBytesSync()..fillRange(f.lengthSync() ~/ 3, f.lengthSync() ~/ 3 * 2, 0)),
    'cut to a half': (f) => f.writeAsBytesSync(f.readAsBytesSync().sublist(0, f.lengthSync() ~/ 2)),
    'empty': (f) => f.writeAsBytesSync([]),
    'some bits': (f) {
      final all = f.readAsBytesSync();
      for (var i = 0; i < 200; i++) {
        all[random.nextInt(all.length)] ^= 1 << random.nextInt(8);
      }
      f.writeAsBytesSync(all);
    },
  };
  damages.forEach((name, damage) {
    test('the largest file of the library: $name', () async {
      final data = '${folder.path}/data', music = '${folder.path}/music';
      makeMusic(music, albums: 6, tracks: 5, seconds: 0.1);
      var s = await openLibrary(data, music);
      List<String> titles(Iterable<Track> tracks) => [for (final t in tracks) t.title];
      final liked = s.albums(sort: Sort.name)[2], song = s.tracks(sort: Sort.name)[7].title;
      s.like(s.tracks(sort: Sort.name)[7], true);
      final list = Item(Kind.playlist, s.newPlaylist('Mine'));
      s.addToPlaylist(list.id, liked);
      final inList = titles(s.tracks(of: list)), all = titles(s.tracks(sort: Sort.name));
      s.close();

      final files = Directory('$data/local').listSync().whereType<File>().toList()..sort((a, b) => b.lengthSync() - a.lengthSync());
      damage(files.first);

      s = Sotto.open(dataFolder: data, silent: true);
      addTearDown(s.close);
      expect(s.source.type, SourceType.local);
      // The library has to recover without a call to scan() or addFolder().
      await until(s, () => !s.scanState.running && s.tracks().length == all.length);
      expect(titles(s.tracks(sort: Sort.name)), all);
      expect(titles(s.tracks(of: Item.liked)), [song]);
      final mine = s.playlists().where((p) => p.title == 'Mine').toList();
      expect(mine, hasLength(1));
      expect(titles(s.tracks(of: mine.first)), inList);
    });
  });
}

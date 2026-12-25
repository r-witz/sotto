// Generates folders of music for the tests and the benchmarks, and opens libraries on them.
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:sotto/sotto.dart';

/// A WAV file of silence with an ID3 tag. [tags] maps frame names such as TIT2 and TPE1 to their text. USLT holds lyrics.
Uint8List song(Map<String, String> tags, {double seconds = 2}) {
  final frames = BytesBuilder();
  tags.forEach((name, value) {
    final text = [3, if (name == 'USLT') ...utf8.encode('eng\x00'), ...utf8.encode(value)];
    frames.add([...ascii.encode(name), ..._big7(text.length), 0, 0, ...text]);
  });
  final id3 = [...ascii.encode('ID3'), 4, 0, 0, ..._big7(frames.length), ...frames.takeBytes()];
  if (id3.length.isOdd) id3.add(0);
  final sound = Uint8List((8000 * seconds).round() * 2);
  final format = [1, 0, 1, 0, ..._little(8000), ..._little(16000), 2, 0, 16, 0];
  final all = BytesBuilder()..add(ascii.encode('WAVE'));
  for (final (name, data) in [('fmt ', format), ('data', sound), ('id3 ', id3)]) {
    all
      ..add(ascii.encode(name))
      ..add(_little(data.length))
      ..add(data);
  }
  return (BytesBuilder()
        ..add(ascii.encode('RIFF'))
        ..add(_little(all.length))
        ..add(all.takeBytes()))
      .takeBytes();
}

List<int> _little(int n) => [n & 255, n >> 8 & 255, n >> 16 & 255, n >> 24 & 255];
List<int> _big7(int n) => [n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127];

/// A square BMP picture of one colour.
Uint8List picture(int side, int rgb) {
  final line = (side * 3 + 3) & ~3, size = line * side;
  final head = [
    0x42, 0x4d, ..._little(54 + size), 0, 0, 0, 0, 54, 0, 0, 0, //
    40, 0, 0, 0, ..._little(side), ..._little(side), 1, 0, 24, 0, ...List.filled(24, 0),
  ];
  final out = Uint8List(54 + size)..setAll(0, head);
  for (var y = 0; y < side; y++) {
    for (var x = 0; x < side; x++) {
      out.setAll(54 + y * line + x * 3, [rgb & 255, rgb >> 8 & 255, rgb >> 16]);
    }
  }
  return out;
}

const names = ['Björk', '坂本龍一', 'Sigur Rós', '🎹 Keys', 'Plain'];
int colourOf(int album) => (album * 2654435761 >> 8 & 0x7f7f7f) + 0x202020;

/// Writes [albums] albums with [tracks] tracks each. The first track of album A has lyrics that begin with 'words of album A'.
void makeMusic(String folder, {int albums = 6, int tracks = 5, double seconds = 2}) {
  for (var a = 0; a < albums; a++) {
    final artist = names[a % names.length], place = Directory('$folder/$artist/Album $a')..createSync(recursive: true);
    File('${place.path}/cover.bmp').writeAsBytesSync(picture(64, colourOf(a)));
    for (var t = 1; t <= tracks; t++) {
      final tags = {'TIT2': 'Song $t of $a', 'TPE1': artist, 'TALB': 'Album $a', 'TRCK': '$t', 'TDRC': '${1980 + a}', 'TCON': 'Jazz'};
      if (t == 1) tags['USLT'] = '[00:00.50]words of album $a\n[00:01.00]the end';
      final file = File('${place.path}/0$t 🎵.wav')..writeAsBytesSync(song(tags, seconds: seconds));
      file.setLastModifiedSync(DateTime.now().subtract(Duration(hours: a + 1)));
    }
  }
}

/// Waits until [now] is true. It is checked after every event.
Future<void> until(Sotto s, bool Function() now, {Duration limit = const Duration(seconds: 20)}) async {
  if (now()) return;
  await for (final _ in s.events.timeout(limit)) {
    if (now()) return;
  }
  throw StateError('Closed while waiting');
}

/// Opens a library, adds the folder [music] and waits until it is scanned.
Future<Sotto> openLibrary(String data, String music) async {
  final s = Sotto.open(dataFolder: data, silent: true);
  if (s.source.type != SourceType.local) {
    s.use(SourceType.local);
    await until(s, () => s.source.type == SourceType.local);
  }
  if (!s.folders.contains(music)) s.addFolder(music);
  await until(s, () => !s.scanState.running);
  return s;
}

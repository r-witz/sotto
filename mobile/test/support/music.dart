// Music for the tests, made here: silence with tags, and covers of plain colours. Nothing of anybody is in this repository.
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

/// The albums: title, artist, year, colour of the cover, tracks. The last one has two discs.
const albums = [
  ('First Light', 'The Lanterns', 2021, 0xd8743a, 9),
  ('Paper Boats', 'Ada Moreau', 2019, 0x3a6ed8, 7),
  ('Quiet Machines', 'Kelp Forest', 2023, 0x2f8f6b, 6),
  ('A Longer Title Than Anybody Would Ever Want to Read on a Phone', 'An Orchestra With an Equally Long Name', 2008, 0xb0a03a, 5),
  ('North', 'The Lanterns', 2024, 0x7a3ad8, 8),
  ('Both Sides', 'Ada Moreau', 1997, 0xd83a5e, 12),
];

/// Writes the albums into [folder]. The first is the newest, and its first track has lyrics.
void makeMusic(String folder) {
  for (final (n, (title, artist, year, colour, tracks)) in albums.indexed) {
    final place = Directory('$folder/$n')..createSync(recursive: true), discs = title == 'Both Sides' ? 2 : 1;
    File('${place.path}/cover.bmp').writeAsBytesSync(_picture(300, colour));
    if (n == 0) File('${place.path}/100.lrc').writeAsStringSync('[00:01.00]The first line\n[00:20.00]The second line\n[00:40.00]The last line\n');
    for (var i = 0; i < tracks; i++) {
      final disc = i * discs ~/ tracks + 1, number = i % (tracks ~/ discs) + 1;
      final tags = {'TIT2': 'Track ${i + 1}', 'TPE1': artist, 'TALB': title, 'TRCK': '$number', 'TPOS': '$disc/$discs', 'TDRC': '$year', 'TCON': 'Ambient'};
      File('${place.path}/${100 + i}.wav')
        ..writeAsBytesSync(_song(tags, seconds: 61 + i * 7))
        ..setLastModifiedSync(DateTime(2026).subtract(Duration(days: n)));
    }
  }
}

/// Writes [count] more albums of one short track each, for a list that is long. Their names begin with the letters from A on.
void makeMany(String folder, int count) {
  for (var n = 0; n < count; n++) {
    final name = '${String.fromCharCode(65 + n * 26 ~/ count)} album $n', place = Directory('$folder/many$n')..createSync(recursive: true);
    File('${place.path}/1.wav').writeAsBytesSync(_song({'TIT2': 'One', 'TPE1': 'Somebody $n', 'TALB': name, 'TRCK': '1', 'TDRC': '${1960 + n}'}, seconds: 2));
  }
}

/// Writes files with missing tags: an album without an artist, a track of The Lanterns without an album, and one with nothing at all. And an album by
/// two artists.
void makeOdd(String folder) {
  void file(String name, Map<String, String> tags) => File('$folder/$name')
    ..createSync(recursive: true)
    ..writeAsBytesSync(_song(tags, seconds: 2));
  file('nobody/1.wav', {'TIT2': 'By Nobody', 'TALB': 'Lost Tape', 'TRCK': '1'});
  file('mixed/1.wav', {'TIT2': 'First Guest', 'TPE1': 'Ada Moreau', 'TALB': 'Mixed Tape', 'TRCK': '1'});
  file('mixed/2.wav', {'TIT2': 'Second Guest', 'TPE1': 'The Lanterns', 'TALB': 'Mixed Tape', 'TRCK': '2'});
  file('loose/loose.wav', {'TIT2': 'Loose Track', 'TPE1': 'The Lanterns'});
  file('bare/bare.wav', {'TIT2': 'Bare Track'});
}

/// A WAV file of silence with an ID3 tag.
Uint8List _song(Map<String, String> tags, {required int seconds}) {
  final frames = BytesBuilder();
  tags.forEach((name, value) {
    final text = [3, ...utf8.encode(value)];
    frames.add([...ascii.encode(name), ..._big7(text.length), 0, 0, ...text]);
  });
  final id3 = [...ascii.encode('ID3'), 4, 0, 0, ..._big7(frames.length), ...frames.takeBytes()];
  if (id3.length.isOdd) id3.add(0);
  const rate = 2000;
  final all = BytesBuilder()..add(ascii.encode('WAVE'));
  for (final (name, data) in [
    ('fmt ', [1, 0, 1, 0, ..._little(rate), ..._little(rate * 2), 2, 0, 16, 0]),
    ('data', Uint8List(rate * seconds * 2)),
    ('id3 ', id3),
  ]) {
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

/// A square BMP picture that goes from [colour] to black.
Uint8List _picture(int side, int colour) {
  final line = (side * 3 + 3) & ~3, size = line * side, out = Uint8List(54 + size);
  out.setAll(0, [0x42, 0x4d, ..._little(54 + size), 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, ..._little(side), ..._little(side), 1, 0, 24, 0]);
  for (var y = 0; y < side; y++) {
    int part(int shift) => (colour >> shift & 255) * (y + side ~/ 3) ~/ (side + side ~/ 3);
    for (var x = 0; x < side; x++) {
      out.setAll(54 + y * line + x * 3, [part(0), part(8), part(16)]);
    }
  }
  return out;
}

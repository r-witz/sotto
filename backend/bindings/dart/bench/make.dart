// Generates a large music folder for the benchmarks: albums of two short tracks, each album with its own cover of 600 pixels. Needs ffmpeg.
//   dart run bench/make.dart FOLDER [ALBUMS]        10,000 albums unless told otherwise
import 'dart:io';

import '../test/world.dart';

void main(List<String> arguments) {
  final folder = arguments[0], albums = arguments.length > 1 ? int.parse(arguments[1]) : 10000;
  final covers = Directory('$folder/covers')..createSync(recursive: true);
  final made = Process.runSync('ffmpeg', [
    '-v',
    'error',
    '-threads',
    '2',
    '-f',
    'lavfi',
    '-i',
    'gradients=s=600x600:n=6:speed=0.3:seed=7,format=yuv420p,noise=alls=9:allf=t,hue=h=n*37,format=yuvj420p', //
    '-frames:v', '$albums', '-q:v', '5', '-start_number', '0', '${covers.path}/%d.jpg',
  ]);
  if (made.exitCode != 0) throw made.stderr as String;
  const words = ['Night', 'River', 'Glass', 'Été', 'Winter', 'Signal', '東京', 'Paper', 'Golden', 'Hour', 'Slow', 'Machine'];
  for (var a = 0; a < albums; a++) {
    final artist = '${words[a % 7]} ${words[a ~/ 7 % 12]} ${a ~/ 4}', title = '${words[a % 11]} ${words[a % 5 + 6]} $a';
    final place = Directory('$folder/music/$artist/$title')..createSync(recursive: true);
    File('${covers.path}/$a.jpg').renameSync('${place.path}/cover.jpg');
    for (var t = 1; t <= 2; t++) {
      final tags = {
        'TIT2': '${words[(a + t) % 12]} ${words[(a * t) % 9]} $t',
        'TPE1': artist,
        'TALB': title,
        'TRCK': '$t',
        'TDRC': '${1960 + a % 66}',
        'TCON': 'Rock',
      };
      File('${place.path}/0$t.wav')
        ..writeAsBytesSync(song(tags, seconds: 0.1))
        ..setLastModifiedSync(DateTime(2024).add(Duration(minutes: a)));
    }
  }
  covers.deleteSync();
}

// Checks that nothing we publish contains the home folder or the user name of whoever built it: the sources, the built libraries, and a release build
// of the example. SOTTO_SHIPPED names another app to check instead of the example.
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:test/test.dart';

/// The home folder and the user name, each as UTF-8 and UTF-16. Common names such as "user" or "builder" are left out.
List<Uint8List> _secrets() {
  final home = Platform.environment['HOME'] ?? '', name = home.split('/').last.toLowerCase();
  final all = [
    if (home.length > 5) home.toLowerCase(),
    if (name.length > 3 && !{'root', 'user', 'home', 'runner', 'builder'}.contains(name)) name,
  ];
  return [
    for (final text in all) ...[
      utf8.encode(text),
      Uint8List.fromList([
        for (final unit in text.codeUnits) ...[unit & 255, unit >> 8],
      ]),
    ],
  ];
}

bool _has(Uint8List bytes, Uint8List what) {
  final last = bytes.length - what.length, first = what[0];
  next:
  for (var i = 0; i <= last; i++) {
    if (bytes[i] | 32 != first | 32) continue;
    for (var j = 1; j < what.length; j++) {
      var c = bytes[i + j];
      if (c >= 65 && c <= 90) c |= 32;
      if (c != what[j]) continue next;
    }
    return true;
  }
  return false;
}

/// The files that contain one of the [_secrets]. An .apk is searched unpacked.
List<String> _tellTales(Directory folder, {bool Function(String path)? skip}) {
  final secrets = _secrets(), found = <String>[];
  void look(String name, Uint8List bytes) {
    if (secrets.any((s) => _has(bytes, s))) found.add(name);
  }

  for (final f in folder.listSync(recursive: true, followLinks: false).whereType<File>()) {
    if (skip?.call(f.path.substring(folder.path.length)) ?? false) continue;
    if (!f.path.endsWith('.apk')) {
      look(f.path, f.readAsBytesSync());
      continue;
    }
    final all = Process.runSync('unzip', ['-p', f.path], stdoutEncoding: null);
    if (all.exitCode != 0) throw StateError('unzip cannot read ${f.path}');
    look(f.path, Uint8List.fromList(all.stdout as List<int>));
  }
  return found;
}

void main() {
  final made = RegExp(r'/(\.dart_tool|build|\.gradle|ephemeral|\.cxx)/|local\.properties$|\.flutter-plugins-dependencies$|GeneratedPluginRegistrant');
  test('the search finds them', () {
    final folder = Directory.systemTemp.createTempSync('sotto_private');
    addTearDown(() => folder.deleteSync(recursive: true));
    final home = Platform.environment['HOME']!;
    File('${folder.path}/a').writeAsStringSync('x${home.toUpperCase()}/y');
    File('${folder.path}/b').writeAsBytesSync([
      1,
      for (final unit in home.codeUnits) ...[unit, 0],
    ]);
    File('${folder.path}/c').writeAsStringSync('nobody');
    expect(_tellTales(folder).map((f) => f.split('/').last).toSet(), {'a', 'b'});
  });
  test('sources and libraries', () => expect(_tellTales(Directory.current, skip: made.hasMatch), isEmpty));

  final shipped = Platform.environment['SOTTO_SHIPPED'];
  final apps = [
    if (shipped != null) shipped else ...['example/build/app/outputs/apk/release', 'example/build/linux/x64/release/bundle'],
  ];
  for (final app in apps) {
    test('the app in $app', () {
      if (shipped == null && !Directory(app).existsSync()) return markTestSkipped('it was not built');
      expect(_tellTales(Directory(app)), isEmpty);
    });
  }
}

// Checks on a phone what the tests on a computer cannot: tokens in the keystore, a server, and how long a chosen folder takes to scan.
//   flutter run --profile -t bench/phone.dart
// Choose a folder in the example app first. The program prints its results and ends.
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:sotto/flutter.dart';

import '../../test/navidrome.dart';
import '../../test/world.dart';

void say(String text) => debugPrint('PHONE $text');

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(const SizedBox());
  try {
    await _all();
  } on Object catch (e, at) {
    say('FAILED $e $at');
  }
  exit(0);
}

Future<Sotto> _open() => Phone.open(channel: 'Playback', silent: true);

Future<void> _all() async {
  final far = await FakeNavidrome.start(), watch = Stopwatch()..start();
  var s = await _open();
  say('device ${s.folders}');
  s.signIn(SourceType.navidrome, address: far.address, user: 'me', password: 'the pässword 🎹');
  await until(s, () => s.source.type == SourceType.navidrome && !s.scanState.running && s.tracks().length == 30);
  watch.reset();
  s.close();
  say('closed in ${watch.elapsedMilliseconds} ms');
  s = await _open();
  say('opened again: ${s.source.type.name}, ${s.tracks().length} tracks');
  s.scan(thorough: true);
  await until(s, () => !s.scanState.running && s.source.connected);
  s.like(s.tracks()[3], !s.tracks()[3].liked);
  for (var i = 0; i < 500 && far.stars == 0; i++) {
    await Future<void>.delayed(const Duration(milliseconds: 20));
  }
  say('the token was kept: ${far.stars == 1}');

  s.use(SourceType.local);
  await until(s, () => s.source.type == SourceType.local);
  for (final thorough in [false, true, false]) {
    watch.reset();
    s.scan(thorough: thorough);
    await until(s, () => s.scanState.running);
    await until(s, () => !s.scanState.running, limit: const Duration(minutes: 10));
    final t = s.scanState;
    say(
      'scan${thorough ? ' of all' : ''}: ${watch.elapsedMilliseconds} ms, ${t.total} files, ${t.added} new, ${t.changed} changed, ${t.unreadable} unreadable, ${t.problem.name}; ${s.tracks().length} tracks',
    );
  }
  final before = s.tracks().length;
  s.addFolder('content://com.android.externalstorage.documents/tree/primary%3AMusic%2FGone');
  await until(s, () => s.scanState.running);
  await until(s, () => !s.scanState.running, limit: const Duration(minutes: 10));
  say('a folder that was never allowed: ${s.scanState.problem.name}; ${s.tracks().length - before} tracks more');
  s.removeFolder('content://com.android.externalstorage.documents/tree/primary%3AMusic%2FGone');
  watch.reset();
  final list = s.albums(sort: Sort.name);
  for (var i = 0; i < 12; i++) {
    list[i];
  }
  say('list of ${list.length} albums and 12 rows: ${watch.elapsedMicroseconds} us');
  s.close();
  say('END');
}

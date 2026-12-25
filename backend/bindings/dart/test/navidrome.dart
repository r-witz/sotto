// A small fake Navidrome server for the tests.
import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'world.dart';

/// Serves 6 albums of 5 tracks, like tests/fake_server.h in the C tests.
final class FakeNavidrome {
  FakeNavidrome._(this.server);
  final HttpServer server;
  int stars = 0;
  String get address => 'http://127.0.0.1:${server.port}';

  static Future<FakeNavidrome> start() async {
    final f = FakeNavidrome._(await HttpServer.bind('127.0.0.1', 0));
    f.server.listen(f._answer);
    return f;
  }

  static Map<String, Object?> _song(int i) => {
    'id': 's$i', 'title': 'Far $i', 'album': 'Far album ${i ~/ 5}', 'albumId': 'a${i ~/ 5}', 'artist': 'Far artist', 'artistId': 'r0', //
    'track': i % 5 + 1, 'duration': 2, 'suffix': 'wav', 'contentType': 'audio/wav', 'coverArt': 'c${i ~/ 5}', 'size': 32000,
  };

  Future<void> _answer(HttpRequest q) async {
    final call = q.uri.pathSegments.last.replaceAll('.view', '');
    final with_ = {...q.uri.queryParameters, ...Uri.splitQueryString(await utf8.decodeStream(q))};
    final id = int.tryParse(with_['id']?.substring(1) ?? '') ?? 0, r = q.response;
    int number(String name, int other) => int.tryParse(with_[name] ?? '') ?? other;
    if (call == 'getCoverArt') {
      r.headers.set('Content-Type', 'image/bmp');
      r.add(picture(60, colourOf(id)));
    } else if (call == 'stream' || call == 'download') {
      final all = song({'TIT2': 'Far $id'}), range = RegExp(r'bytes=(\d+)-(\d*)').firstMatch(q.headers.value('range') ?? '');
      final from = int.parse(range?[1] ?? '0'), to = (int.tryParse(range?[2] ?? '') ?? all.length - 1).clamp(0, all.length - 1);
      r.headers.set('Content-Type', 'audio/wav');
      r.headers.set('Accept-Ranges', 'bytes');
      if (range != null) {
        r.statusCode = 206;
        r.headers.set('Content-Range', 'bytes $from-$to/${all.length}');
      }
      r.contentLength = to + 1 - from;
      r.add(Uint8List.sublistView(all, from, to + 1));
    } else {
      if (call == 'star') stars++;
      r.headers.set('Content-Type', 'application/json');
      r.write(
        jsonEncode({
          'subsonic-response': {
            'status': 'ok', 'version': '1.16.1', 'type': 'navidrome', 'openSubsonic': true, //
            ...switch (call) {
              'getScanStatus' => {
                'scanStatus': {'scanning': false, 'count': 30, 'lastScan': '2026-01-01T00:00:00Z'},
              },
              'getPlaylists' => {
                'playlists': {'playlist': <Object>[]},
              },
              'getStarred2' => {
                'starred2': {'song': <Object>[]},
              },
              'getAlbumList2' => {
                'albumList2': {
                  'album': [
                    for (var i = number('offset', 0); i < 6 && i < number('offset', 0) + number('size', 10); i++)
                      {'id': 'a$i', 'name': 'Far album $i', 'coverArt': 'c$i', 'created': '2025-01-01T00:00:00Z'},
                  ],
                },
              },
              'search3' => {
                'searchResult3': {
                  'song': [for (var i = number('songOffset', 0); i < 30 && i < number('songOffset', 0) + number('songCount', 20); i++) _song(i)],
                },
              },
              'getAlbum' => {
                'album': {
                  'song': [for (var i = id * 5; i < id * 5 + 5; i++) _song(i)],
                },
              },
              _ => <String, Object?>{},
            },
          },
        }),
      );
    }
    await r.close();
  }
}

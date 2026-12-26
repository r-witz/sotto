// A small music server for the tests. It speaks as much of the Subsonic protocol as the library asks for, and can go wrong in all the usual ways.
import 'dart:convert';
import 'dart:io';

import 'package:sotto/sotto.dart' show SourceType, Sotto;

import 'music.dart';

/// How the server behaves.
enum Mood {
  well,

  /// Every request fails.
  failing,

  /// Requests are taken and never answered.
  silent,

  /// Nobody is let in.
  refusing,
}

/// Serves the albums of music.dart, whose files lie in [folder].
final class MusicServer {
  MusicServer._(this.folder, this._http) : _port = _http.port;
  final String folder;
  HttpServer _http;
  Mood mood = Mood.well;

  static const user = 'mara', password = 'open sesame';
  final int _port;
  String get address => 'http://127.0.0.1:$_port';

  static Future<MusicServer> start(String folder) async {
    HttpOverrides.global = null; // the one of the test binding answers every request with an error
    final server = MusicServer._(folder, await HttpServer.bind(InternetAddress.loopbackIPv4, 0));
    server._http.listen(server._answer);
    return server;
  }

  Future<void> goAway() => _http.close(force: true);

  Future<void> comeBack() async {
    _http = await HttpServer.bind(InternetAddress.loopbackIPv4, _port);
    _http.listen(_answer);
  }

  /// Signs in and waits for the music.
  Future<void> signIn(Sotto sotto) async {
    sotto.signIn(SourceType.navidrome, address: address, user: user, password: password);
    await happens(() => sotto.source.type == SourceType.navidrome && !sotto.scanState.running && sotto.albums().length == albums.length);
  }

  Future<void> _answer(HttpRequest request) async {
    final call = request.uri.pathSegments.last.replaceAll('.view', ''), asked = {...request.uri.queryParameters}, answer = request.response;
    try {
      if (request.method == 'POST') asked.addAll(Uri.splitQueryString(await utf8.decodeStream(request)));
      switch (mood) {
        case Mood.silent:
          return;
        case Mood.failing:
          answer.statusCode = HttpStatus.internalServerError;
        case Mood.refusing when call != 'getOpenSubsonicExtensions':
          _write(answer, {
            'error': {'code': 40, 'message': 'Wrong username or password'},
          });
        case Mood.well || Mood.refusing:
          await _well(call, asked, answer);
      }
      await answer.close();
    } on IOException {
      return; // the app or the test has ended the connection
    }
  }

  Future<void> _well(String call, Map<String, String> asked, HttpResponse answer) async {
    switch (call) {
      case 'stream':
        final file = File('$folder/${asked['id']!.replaceAll('-', '/')}.wav');
        answer
          ..headers.contentType = ContentType('audio', 'wav')
          ..contentLength = file.lengthSync();
        await answer.addStream(file.openRead());
      case 'getCoverArt':
        answer.headers.contentType = ContentType('image', 'bmp');
        await answer.addStream(File('$folder/${asked['id']}/cover.bmp').openRead());
      case 'getAlbumList2':
        _write(answer, {
          'albumList2': {
            'album': _part([for (var n = 0; n < albums.length; n++) _album(n)], asked['offset'], asked['size']),
          },
        });
      case 'getAlbum':
        final n = int.parse(asked['id']!);
        _write(answer, {
          'album': {..._album(n), 'song': _songs(n)},
        });
      case 'search3':
        _write(answer, {
          'searchResult3': {
            'song': _part([for (var n = 0; n < albums.length; n++) ..._songs(n)], asked['songOffset'], asked['songCount']),
          },
        });
      case 'getScanStatus':
        _write(answer, {
          'scanStatus': {
            'scanning': false,
            'count': [for (final album in albums) album.$5].reduce((a, b) => a + b),
            'lastScan': '2026-01-01T00:00:00Z',
          },
        });
      default:
        _write(answer, {});
    }
  }

  static List<Object> _part(List<Object> all, String? from, String? count) =>
      all.skip(int.parse(from ?? '0')).take(int.parse(count ?? '${all.length}')).toList();

  static Map<String, Object> _album(int n) {
    final (title, artist, year, _, tracks) = albums[n];
    return {
      'id': '$n',
      'name': title,
      'artist': artist,
      'artistId': artist,
      'year': year,
      'coverArt': '$n',
      'songCount': tracks,
      'created': '2026-01-${20 - n}T00:00:00Z',
    };
  }

  List<Object> _songs(int n) {
    final (title, artist, year, _, tracks) = albums[n];
    return [
      for (var i = 0; i < tracks; i++)
        {
          'id': '$n-${100 + i}',
          'title': 'Track ${i + 1}',
          'album': title,
          'albumId': '$n',
          'artist': artist,
          'artistId': artist,
          'track': i + 1,
          'year': year,
          'duration': 61 + i * 7,
          'suffix': 'wav',
          'contentType': 'audio/wav',
          'size': File('$folder/$n/${100 + i}.wav').lengthSync(),
          'coverArt': '$n',
          'created': '2026-01-${20 - n}T00:00:00Z',
        },
    ];
  }

  static void _write(HttpResponse answer, Map<String, Object> what) => answer
    ..headers.contentType = ContentType.json
    ..write(
      jsonEncode({
        'subsonic-response': {
          'status': what.containsKey('error') ? 'failed' : 'ok',
          'version': '1.16.1',
          'type': 'navidrome',
          'serverVersion': '0.66.0',
          'openSubsonic': true,
          ...what,
        },
      }),
    );
}

/// Waits, outside of the time of a test, until something has happened.
Future<void> happens(bool Function() happened, {String what = 'This'}) async {
  final late = DateTime.now().add(const Duration(seconds: 20));
  while (!happened()) {
    if (DateTime.now().isAfter(late)) throw StateError('$what did not happen');
    await Future<void>.delayed(const Duration(milliseconds: 20));
  }
}

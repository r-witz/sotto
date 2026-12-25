// Tests lib/src/http.dart against a real server on this computer, by the rules of sotto_host in sotto.h, and then a whole library from a small fake
// Navidrome.
import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:sotto/sotto.dart';
import 'package:sotto/src/http.dart';
import 'package:test/test.dart';

import 'navidrome.dart';
import 'world.dart';

typedef Answer = ({int? status, Map<String, String> headers, List<int> body, Problem problem});

/// Wraps [Http], so that a test can await each answer.
final class Client {
  late final http = Http(
    head: (id, status, headers) {
      heads.add(id);
      _status[id] = status;
      _headers[id] = {for (var i = 0; i < headers.length; i += 2) headers[i]: headers[i + 1]};
    },
    body: (id, bytes) => (_bodies[id] ??= BytesBuilder()).add(bytes),
    done: (id, problem) => _done[id]!.complete((status: _status[id], headers: _headers[id] ?? {}, body: _bodies[id]?.takeBytes() ?? <int>[], problem: problem)),
  );
  final heads = <int>[], _status = <int, int>{}, _headers = <int, Map<String, String>>{}, _bodies = <int, BytesBuilder>{};
  final _done = <int, Completer<Answer>>{};
  int _last = 0;

  Uint8List _bytes(String text) => utf8.encode(text);
  (int, Future<Answer>) send(String url, {String method = 'GET', String body = '', List<String> headers = const []}) {
    final id = ++_last, done = _done[id] = Completer();
    http.start([id, 0, _bytes(body), _bytes(method), _bytes(url), ...headers.map(_bytes)]);
    return (id, done.future);
  }

  Future<Answer> get(String url) => send(url).$2;
  bool isDone(int id) => _done[id]!.isCompleted;
}

void main() {
  late HttpServer server;
  late String at;
  final client = Client();
  final held = <HttpResponse>[];
  var closed = 0;
  setUpAll(() async {
    server = await HttpServer.bind('127.0.0.1', 0);
    at = 'http://127.0.0.1:${server.port}';
    server.listen((q) async {
      final r = q.response;
      switch (q.uri.path) {
        case '/redirect':
          r
            ..statusCode = 302
            ..headers.set('Location', '$at/elsewhere');
        case '/echo':
          final sent = await utf8.decodeStream(q);
          final seen = <String, String>{};
          q.headers.forEach((k, v) => seen[k] = v.join(', '));
          r.write(jsonEncode({'method': q.method, 'headers': seen, 'body': sent, 'query': q.uri.query}));
        case '/packed':
          r.headers.set('Content-Encoding', 'gzip');
          r.add(gzip.encode(utf8.encode('unpacked ' * 1000)));
        case '/part':
          r
            ..statusCode = 206
            ..headers.set('Content-Range', 'bytes 5-9/100')
            ..contentLength = 5
            ..write('56789');
        case '/large':
          for (var i = 0; i < 64; i++) {
            r.add(Uint8List(65536)..fillRange(0, 65536, i));
            await r.flush();
          }
        case '/slow':
          r.bufferOutput = false;
          r.write('first');
          held.add(r);
          unawaited(r.done.then((_) => closed++, onError: (_) => closed++));
          return;
        case '/short':
          final socket = await r.detachSocket(writeHeaders: false);
          socket.write('HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nonly this');
          await socket.flush();
          socket.destroy();
          return;
        default:
          r.statusCode = 404;
      }
      await r.close();
    });
  });
  tearDownAll(() async {
    client.http.close();
    await server.close(force: true);
  });

  test('redirects are given back, errors of the server are answers', () async {
    final a = await client.get('$at/redirect');
    expect((a.status, a.headers['location'], a.problem), (302, '$at/elsewhere', Problem.ok));
    expect((await client.get('$at/none')).status, 404);
  });
  test('what is sent arrives', () async {
    final (_, done) = client.send(
      '$at/echo?q=a%2Fb&u=%C3%A9',
      method: 'POST',
      body: 'söng',
      headers: ['Range', 'bytes=0-', 'Accept-Encoding', 'identity', 'X-Emby', 'Token="é"'],
    );
    final got = jsonDecode(utf8.decode((await done).body)) as Map;
    final headers = got['headers'] as Map;
    expect((got['method'], got['body'], got['query']), ('POST', 'söng', 'q=a%2Fb&u=%C3%A9'));
    expect((headers['range'], headers['accept-encoding'], headers['user-agent'], headers['content-length']), ('bytes=0-', 'identity', 'Sotto', '5'));
    expect(headers['x-emby'], 'Token="?"');
  });
  test('packed answers are unpacked, parts are parts', () async {
    expect(utf8.decode((await client.get('$at/packed')).body), 'unpacked ' * 1000);
    final a = await client.get('$at/part');
    expect((a.status, a.headers['content-range'], utf8.decode(a.body)), (206, 'bytes 5-9/100', '56789'));
  });
  test('a large one, whole and in order', () async {
    final a = await client.get('$at/large');
    expect(a.body.length, 64 * 65536);
    expect([for (var i = 0; i < 64; i++) a.body[i * 65536 + 7]], List.generate(64, (i) => i));
  });
  test('cut short or not there is no connection', () async {
    expect((await client.get('$at/short')).problem, Problem.noConnection);
    expect((await client.get('http://127.0.0.1:1/')).problem, Problem.noConnection);
    expect((await client.get('http://sotto.invalid/')).problem, Problem.noConnection);
    expect((await client.get('not a url')).problem, Problem.noConnection);
  });
  test('cancel, at any moment', () async {
    final (first, _) = client.send('$at/slow');
    client.http.cancel(first); // not connected yet
    final (id, _) = client.send('$at/slow');
    while (!client.heads.contains(id)) {
      await Future<void>.delayed(const Duration(milliseconds: 1));
    }
    client.http.cancel(id);
    client.http.cancel(id);
    client.http.cancel(12345);
    for (var i = 0; i < 200 && closed < held.length; i++) {
      held.last.write('more');
      await Future<void>.delayed(const Duration(milliseconds: 5));
    }
    expect(closed, held.length, reason: 'the connection is closed');
    expect((client.isDone(first), client.isDone(id), client.heads.contains(first)), (false, false, false));
    for (var i = 0; i < 100; i++) {
      final (id, _) = client.send('$at/large');
      await Future<void>.delayed(Duration(microseconds: i * 60));
      client.http.cancel(id);
    }
    expect((await client.get('$at/part')).problem, Problem.ok);
  });

  test('closing while it connects', () async {
    for (var i = 0; i < 400; i++) {
      final c = Client();
      for (var j = 0; j < 8; j++) {
        c.send('$at/part'); // more requests than there are connections
      }
      await Future<void>.delayed(Duration(microseconds: i * 5));
      c.http.close();
      expect(c.isDone(1) && c.heads.isEmpty, false);
    }
    await Future<void>.delayed(const Duration(milliseconds: 50));
  });

  test('certificates', () async {
    final folder = Directory.systemTemp.createTempSync('sotto_tls');
    addTearDown(() => folder.deleteSync(recursive: true));
    void make(String name, String host) {
      final made = Process.runSync('openssl', [
        'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-days', '2', '-subj', '/CN=$host', //
        '-addext', 'subjectAltName=DNS:$host', '-keyout', '${folder.path}/$name.key', '-out', '${folder.path}/$name.crt',
      ]);
      expect(made.exitCode, 0, reason: '${made.stderr}');
    }

    Future<HttpServer> serve(String name) async {
      final context = SecurityContext()
        ..useCertificateChain('${folder.path}/$name.crt')
        ..usePrivateKey('${folder.path}/$name.key');
      return await HttpServer.bindSecure('127.0.0.1', 0, context)
        ..listen((q) => q.response.close(), onError: (_) {});
    }

    make('good', 'localhost');
    make('other', 'music.example');
    final good = await serve('good'), other = await serve('other');
    expect((await client.get('https://localhost:${good.port}/')).problem, Problem.notTrusted);
    final trusted = SecurityContext(withTrustedRoots: true)
      ..setTrustedCertificates('${folder.path}/good.crt')
      ..setTrustedCertificates('${folder.path}/other.crt');
    Http.trust = Future.delayed(const Duration(milliseconds: 100), () => trusted);
    final trusting = Client();
    expect((await trusting.get('https://localhost:${good.port}/')).status, 200);
    expect((await trusting.get('https://localhost:${other.port}/')).problem, Problem.notTrusted, reason: 'another name');
    final none = await ServerSocket.bind('127.0.0.1', 0)
      ..listen((s) => s.destroy());
    expect((await trusting.get('https://localhost:${none.port}/')).problem, Problem.noConnection, reason: 'closed while shaking hands');
    trusting.http.close();
    Http.trust = null;
    await Future.wait([good.close(force: true), other.close(force: true), none.close()]);
  });

  test('a library from a server', () async {
    final far = await FakeNavidrome.start(), base = Directory.systemTemp.createTempSync('sotto_far');
    final s = Sotto.open(dataFolder: base.path, silent: true);
    addTearDown(() {
      s.close(); // needed when the test failed halfway
      base.deleteSync(recursive: true);
    });
    s.signIn(SourceType.navidrome, address: far.address, user: 'me', password: 'the password');
    await until(s, () => s.source.type == SourceType.navidrome && !s.scanState.running && s.tracks().length == 30);
    expect(s.signInState.problem, Problem.ok);
    expect(s.albums(), hasLength(6));
    expect(s.source.address, far.address);
    final album = s.albums(find: 'album 2').single;
    s.play(album);
    await until(s, () => s.player.playing && !s.player.waiting && s.player.track != 0);
    while (Sotto.positionOf(s.player) <= const Duration(milliseconds: 200)) {
      await Future<void>.delayed(const Duration(milliseconds: 20)); // there is no event for the position
    }
    Picture? cover;
    await until(s, () => (cover = s.cover(album.cover, 50)) != null);
    expect(cover!.width, 50);
    s.like(s.tracks()[3], true);
    for (var i = 0; i < 500 && far.stars == 0; i++) {
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
    expect(far.stars, 1);
    // Closes while a scan and a stream are running.
    s.scan(thorough: true);
    s.play(Item.everything, shuffle: true);
    await Future<void>.delayed(const Duration(milliseconds: 5));
    s.close();
    final again = Sotto.open(dataFolder: base.path, silent: true);
    expect(again.tracks(), hasLength(30));
    again.close();

    final wrong = Sotto.open(dataFolder: '${base.path}/wrong', silent: true);
    wrong.signIn(SourceType.navidrome, address: 'http://127.0.0.1:1', user: 'me', password: 'x');
    await until(wrong, () => !wrong.signInState.running);
    expect(wrong.signInState.problem, Problem.noConnection);
    wrong.close();
    await far.server.close(force: true);
  });
}

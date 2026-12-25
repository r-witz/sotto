// The HTTP requests of the library, made with dart:io. It only carries bytes: what they mean is up to the C code.
import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'types.dart';

/// Makes the requests of the library with [HttpClient], by the rules of sotto_host in sotto.h: redirects are passed back instead of followed, and
/// only connecting has a time limit.
final class Http {
  Http({required this.head, required this.body, required this.done});

  /// Certificates to trust besides those of the system. The first request of each client waits for them; later changes have no effect on it.
  static Future<SecurityContext?>? trust;

  /// Where the answers go. The headers are a flat list: name, value, name, value ...
  final void Function(int id, int status, List<String> headers) head;
  final void Function(int id, Uint8List bytes) body;
  final void Function(int id, Problem problem) done;

  /// All work runs in this zone, which swallows errors that nobody handles. When a client is closed while it is still connecting, dart:io throws
  /// such an error. Messages arrive in the root zone and [close] may be called from any zone, and errors do not cross from one error zone to
  /// another, so without a zone of our own that error would end the isolate.
  final _zone = Zone.current.fork(specification: ZoneSpecification(handleUncaughtError: (_, _, _, _, _) {}));
  HttpClient? _client;
  final _running = <int, HttpClientRequest?>{}; // null: not connected yet
  final _refused = <String>{}; // servers (host:port) whose certificate was refused

  /// Starts a request. The layout of [message] is described at http() in native/sotto_dart.c.
  void start(List<Object?> message) => _zone.run(() => _start(message));

  Future<void> _start(List<Object?> message) async {
    final id = message[0] as int, content = message[2] as Uint8List;
    String text(int i) => utf8.decode(message[i] as Uint8List, allowMalformed: true);
    bool cancelled() => !_running.containsKey(id);
    _running[id] = null;
    var problem = Problem.ok;
    String? server;
    try {
      final url = Uri.parse(text(4));
      server = '${url.host}:${url.port}';
      final trusted = await trust;
      if (cancelled()) return;
      final request = await (_client ??= _connect(trusted)).openUrl(text(3), url);
      if (cancelled()) return request.abort();
      _running[id] = request;
      request
        ..followRedirects = false
        ..contentLength = content.length;
      for (var i = 5; i + 1 < message.length; i += 2) {
        // dart:io only sends ASCII in headers, but the name of a device may contain other characters.
        request.headers.set(text(i), text(i + 1).replaceAll(RegExp(r'[^ -~]'), '?'));
      }
      if (content.isNotEmpty) request.add(content);
      final answer = await request.close(), headers = <String>[];
      if (cancelled()) return;
      _refused.remove(server);
      answer.headers.forEach((name, values) {
        for (final value in values) {
          headers.addAll([name, value]);
        }
      });
      head(id, answer.statusCode, headers);
      await for (final part in answer) {
        if (cancelled()) return;
        body(id, part is Uint8List ? part : Uint8List.fromList(part));
      }
    } on HandshakeException {
      problem = _refused.contains(server) ? Problem.notTrusted : Problem.noConnection;
    } catch (_) {
      problem = Problem.noConnection;
    }
    if (cancelled()) return;
    _running.remove(id);
    done(id, problem);
  }

  HttpClient _connect(SecurityContext? trusted) => HttpClient(context: trusted)
    ..userAgent = 'Sotto'
    ..connectionTimeout = const Duration(seconds: 15)
    ..maxConnectionsPerHost = 6
    ..badCertificateCallback = (_, host, port) {
      _refused.add('$host:$port');
      return false;
    };

  void cancel(int id) => _zone.run(() => _running.remove(id)?.abort());

  void close() => _zone.run(() {
    _running.clear();
    _client?.close(force: true);
  });
}

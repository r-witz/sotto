/// Sotto in a Flutter app: covers as images, and on phones the lock screen, headset buttons, interruptions and folders.
library;

import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import 'sotto.dart';
import 'src/http.dart';
import 'src/sotto.dart' show pictureOf, showOnLockScreen;

export 'sotto.dart';

/// A cover for [Image] and [DecorationImage], as a square of [side] physical pixels.
///
/// A cover that is ready is drawn in the same frame. One that a list has scrolled past before it was ready is not requested again.
///
/// Create a new [CoverImage] in every build, and rebuild at [EventType.covers]: a cover keeps its id when its picture changes.
@immutable
final class CoverImage extends ImageProvider<CoverImage> {
  CoverImage(this.sotto, this.cover, this.side) : _picture = pictureOf(sotto, cover);
  final Sotto sotto;
  final int cover, side, _picture;

  @override
  Future<CoverImage> obtainKey(ImageConfiguration configuration) => SynchronousFuture(this);
  @override
  ImageStreamCompleter loadImage(CoverImage key, ImageDecoderCallback decode) => _CoverStream(key);
  @override
  bool operator ==(Object other) =>
      other is CoverImage && other.cover == cover && other.side == side && other._picture == _picture && identical(other.sotto, sotto);
  @override
  int get hashCode => Object.hash(cover, side, _picture);
}

final class _CoverStream extends ImageStreamCompleter {
  _CoverStream(this._key) {
    if (!_ask()) _waiting = _key.sotto.events.listen(_look);
  }
  final CoverImage _key;
  StreamSubscription<Event>? _waiting;
  int _listeners = 0; // the first one is Flutter's image cache

  @override
  void addListener(ImageStreamListener listener) {
    _listeners++;
    super.addListener(listener);
  }

  @override
  void removeListener(ImageStreamListener listener) {
    _listeners--;
    super.removeListener(listener);
  }

  /// Requests the picture. Returns true when there is nothing left to wait for: it is ready, or there is none.
  bool _ask() {
    try {
      final picture = _key.sotto.cover(_key.cover, _key.side);
      if (picture == null) return false;
      final image = picture.toImage();
      picture.free();
      if (image is ui.Image) {
        _show(image);
      } else {
        unawaited(image.then(_show));
      }
    } on SottoException catch (e) {
      scheduleMicrotask(() => reportError(exception: e, silent: true)); // later, when Image listens and can show its errorBuilder
    }
    return true;
  }

  void _show(ui.Image image) => setImage(ImageInfo(image: image));

  void _look(Event e) {
    if (e.type != EventType.source && (e.type != EventType.picture || !e.isAbout(_key.cover))) return;
    final forgotten = _listeners < 2 || e.type == EventType.source;
    if (!forgotten && !_ask()) return;
    unawaited(_waiting?.cancel());
    if (forgotten) PaintingBinding.instance.imageCache.evict(_key);
  }
}

extension PictureImage on Picture {
  /// Copies the pixels, so [free] may be called right away. The caller disposes of the image.
  FutureOr<ui.Image> toImage() => read((rgba) => _image(rgba, width, height));
}

extension LookImage on Look {
  /// The [backdrop] as an image, to be drawn enlarged. The caller disposes of it.
  FutureOr<ui.Image> toImage() => _image(backdrop, Look.side, Look.side);
}

bool _canAtOnce = true;

/// Returns the image at once with Impeller. Skia, which widget tests and old devices use, can only do it later.
FutureOr<ui.Image> _image(Uint8List rgba, int width, int height) {
  if (_canAtOnce) {
    try {
      return ui.decodeImageFromPixelsSync(rgba, width, height, ui.PixelFormat.rgba8888);
    } on Object {
      _canAtOnce = false;
    }
  }
  final done = Completer<ui.Image>();
  ui.decodeImageFromPixels(Uint8List.fromList(rgba), width, height, ui.PixelFormat.rgba8888, done.complete);
  return done.future;
}

/// What Sotto needs from a phone: its folders, its lock screen and its headset.
abstract final class Phone {
  static const _channel = MethodChannel('app.sotto');

  /// Opens Sotto in the folders of the app and connects it to the phone until it is closed:
  ///
  /// - music keeps playing in the background and shows on the lock screen;
  /// - the buttons of the lock screen and of a headset work;
  /// - a call or another app interrupts the music, and unplugging the headset pauses it;
  /// - everything is saved when the app goes to the background.
  ///
  /// The activity of an Android app has to be a SottoActivity.
  ///
  /// [channel] is the name of the notification in the settings of Android, for example 'Playback'.
  static Future<Sotto> open({required String channel, bool silent = false}) async {
    final place = (await _channel.invokeMapMethod<String, String>('prepare'))!;
    if (Platform.isAndroid) Http.trust ??= _certificates();
    final s = Sotto.open(dataFolder: place['data']!, cacheFolder: place['cache'], deviceName: place['device'], silent: silent);
    showOnLockScreen(s);
    await _channel.invokeMethod<void>('opened');
    final life = AppLifecycleListener(onHide: s.rest);
    _Shown(s, channel)._show();
    s.events.listen(
      null,
      onDone: () {
        life.dispose();
        unawaited(_channel.invokeMethod<void>('hide'));
      },
    );
    return s;
  }

  /// The certificates that the user has added to the device, for example for a server at home. Reading them takes Android a second or more.
  static Future<SecurityContext?> _certificates() async {
    final all = await _channel.invokeMethod<String>('certificates');
    return all == null || all.isEmpty ? null : (SecurityContext(withTrustedRoots: true)..setTrustedCertificatesBytes(utf8.encode(all)));
  }

  /// Lets the user choose a folder of music, for [Sotto.addFolder]. It stays readable after a restart. Returns null when none was chosen.
  static Future<String?> pickFolder() => _channel.invokeMethod<String>('pickFolder');

  /// Asks whether the app may read all music of the device, and returns the folder that stands for it, for [Sotto.addFolder]. It contains the memory of the
  /// phone and its cards, without podcasts, recordings and ringtones. Returns null when the user refused, and always on iOS, which has no such folder.
  ///
  /// Android then shows the app only sound files: covers and lyrics have to be inside them. A folder from [pickFolder] has everything.
  static Future<String?> askForMusic() => _channel.invokeMethod<String>('askForMusic');

  /// Opens a link in the browser of the phone. Returns false when nothing can open it.
  static Future<bool> openLink(String link) async => (await _channel.invokeMethod<bool>('openLink', link))!;
}

/// Tells the phone what is playing whenever it changes.
final class _Shown {
  _Shown(this._s, this._name) {
    _s.events.listen((e) {
      final about = switch (e.type) {
        EventType.track || EventType.player || EventType.queue || EventType.source => true,
        EventType.picture => _waits && e.isAbout(_cover),
        EventType.covers => e.id == 0 || e.id == _cover,
        _ => false,
      };
      if (about) _show();
    });
  }
  static const _side = 512; // size of the cover in pixels
  final Sotto _s;
  final String _name;
  int _cover = 0;
  bool _waits = false;
  Map<String, Object?> _last = const {};

  void _show() {
    final p = _s.player, t = p.track == 0 ? null : _s.track(p.track);
    if (t == null && _last.isEmpty) return; // nothing has played yet
    String? file;
    _cover = t?.cover ?? 0;
    _waits = false;
    if (_cover != 0) {
      try {
        file = _s.coverFile(_cover, _side);
        _waits = file == null;
      } on SottoException {
        // shown without a cover
      }
    }
    final now = {
      'channel': _name,
      'entry': p.entry,
      'title': t?.title ?? '',
      'artist': t?.artistName ?? '',
      'album': t?.albumTitle ?? '',
      'cover': file,
      'length': p.length.inMilliseconds,
      'position': Sotto.positionOf(p).inMilliseconds,
      'playing': p.playing,
      'waiting': p.waiting,
      'canNext': p.canNext,
      'canPrevious': p.canPrevious,
    };
    if (mapEquals(now, _last)) return;
    _last = now;
    unawaited(Phone._channel.invokeMethod<void>('show', now));
  }
}

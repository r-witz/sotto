import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

/// Whether the server has been out of reach for so long that the user should know. Always false for local files.
///
/// A connection that is lost for a moment, as in a lift, is nobody's concern.
final class Connection extends ValueNotifier<bool> {
  Connection(this._sotto, this._player, this._visible) : super(false) {
    _player.addListener(_playing);
    _visible.addListener(_askAgain);
    addListener(_askAgain);
    look();
  }

  final Sotto _sotto;
  final ValueListenable<PlayerState> _player;
  final ValueListenable<bool> _visible;
  Timer? _wait, _doubt, _again;
  int _asked = 0;
  static const _patience = Duration(seconds: 5);

  bool get _onServer => switch (_sotto.source.type) {
    SourceType.none || SourceType.local => false,
    _ => true,
  };

  /// Asks the library again. Call this when it says that something about the server may have changed.
  void look() {
    if (!_onServer || _sotto.source.connected) {
      _wait?.cancel();
      _wait = null;
      value = false;
    } else if (_player.value.waiting) {
      value = true; // the user has waited already
    } else if (!value) {
      _wait ??= Timer(_patience, () {
        _wait = null;
        value = _onServer && !_sotto.source.connected;
      });
    }
  }

  /// A track that does not come may mean that the server has gone. The library only knows after it has asked for changes.
  void _playing() {
    if (!_player.value.waiting) {
      _doubt?.cancel();
      _doubt = null;
    } else if (_onServer) {
      _doubt ??= Timer(value ? Duration.zero : _patience, () {
        if (_onServer && !_sotto.scanState.running) _sotto.scan();
      });
    }
  }

  /// Asks now and then whether the server is back, less often with time, and not while nobody looks.
  void _askAgain() {
    _again?.cancel();
    if (!value) _asked = 0;
    if (!value || !_visible.value) return;
    _again = Timer(Duration(seconds: _asked < 3 ? 10 : 60), () {
      _asked++;
      if (!_sotto.scanState.running) _sotto.scan();
      _askAgain();
    });
  }

  @override
  void dispose() {
    _player.removeListener(_playing);
    _visible.removeListener(_askAgain);
    _again?.cancel();
    _wait?.cancel();
    _doubt?.cancel();
    super.dispose();
  }
}

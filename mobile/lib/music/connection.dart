import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

/// Whether the server has been out of reach for so long that the user should know. Always false for local files.
///
/// A connection that is lost for a moment, as in a lift, is nobody's concern.
final class Connection extends ValueNotifier<bool> {
  Connection(this._sotto) : super(false) {
    look();
  }

  final Sotto _sotto;
  Timer? _wait;
  static const _patience = Duration(seconds: 5);

  bool get _lost => switch (_sotto.source.type) {
    SourceType.none || SourceType.local => false,
    _ => !_sotto.source.connected,
  };

  /// Asks the library again. Call this when it says that something about the server may have changed.
  void look() {
    if (!_lost) {
      _wait?.cancel();
      _wait = null;
      value = false;
    } else if (!value) {
      _wait ??= Timer(_patience, () {
        _wait = null;
        value = _lost;
      });
    }
  }

  @override
  void dispose() {
    _wait?.cancel();
    super.dispose();
  }
}

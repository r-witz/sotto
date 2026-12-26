import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

/// One timer for everything that moves by itself: while music plays, progress lines, times and the bars beside the current track.
///
/// Every frame that is drawn costs battery, so nothing here runs at the rate of the screen. Each listener says how often it needs to move, listeners
/// that are due at about the same time share one frame, and the timer stops when the music does or when nobody can see the app.
final class Beat {
  /// Without a [player] it runs whenever the app can be seen, for what moves while the user waits.
  Beat(this._visible, {this._player}) {
    _player?.addListener(_plan);
    _visible.addListener(_plan);
  }

  final ValueListenable<PlayerState>? _player;
  final ValueListenable<bool> _visible;
  final _all = <VoidCallback, _Turn>{};
  Timer? _timer;

  /// How far apart two listeners may be to share a frame.
  static const _together = Duration(milliseconds: 40);

  /// Calls [move] about every [every] while it runs. Calling it again changes the interval.
  void add(VoidCallback move, Duration every) {
    _all[move] = _Turn(every, _now + every);
    _plan();
  }

  void remove(VoidCallback move) {
    _all.remove(move);
    _plan();
  }

  bool get _runs {
    if (_all.isEmpty || !_visible.value) return false;
    final player = _player?.value;
    return player == null || player.playing && !player.waiting;
  }

  Duration get _now => Duration(milliseconds: _clock.elapsedMilliseconds);
  final _clock = Stopwatch()..start();

  void _plan() {
    _timer?.cancel();
    _timer = null;
    if (!_runs) return;
    final next = _all.values.map((t) => t.due).reduce((a, b) => a < b ? a : b), wait = next - _now;
    _timer = Timer(wait.isNegative ? Duration.zero : wait, _strike);
  }

  void _strike() {
    final now = _now;
    for (final MapEntry(key: move, value: turn) in _all.entries.toList()) {
      if (turn.due > now + _together) continue;
      turn.due = now + turn.every;
      move();
    }
    _plan();
  }

  void dispose() {
    _player?.removeListener(_plan);
    _visible.removeListener(_plan);
    _timer?.cancel();
    _all.clear();
  }
}

final class _Turn {
  _Turn(this.every, this.due);
  final Duration every;
  Duration due;
}

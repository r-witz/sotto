import 'dart:math';

import 'package:flutter/gestures.dart';
import 'package:flutter/scheduler.dart';
import 'package:flutter/widgets.dart';

/// Where a row in [page] can be seen, from the top of the screen. [covered] is what other things lie over.
({double top, double bottom}) clearOf(ScrollableState page, EdgeInsets covered) {
  final box = page.context.findRenderObject()! as RenderBox, top = box.localToGlobal(Offset.zero).dy;
  return (top: top + covered.top, bottom: top + box.size.height - covered.bottom);
}

/// Keeps a row that is dragged where it can be seen, and scrolls the page while the finger goes on beyond that.
///
/// Flutter would scroll only once the row reaches the edge of the page itself, and that lies behind the small player.
class HeldRow implements Drag {
  HeldRow(this._row, this._page, {required double top, required double height, required ({double top, double bottom}) clear})
    : _wanted = top,
      _at = top,
      // A row that was taken half covered must not jump.
      _least = min(top, clear.top),
      _most = max(top, clear.bottom - height);
  final Drag _row;
  final ScrollPosition _page;
  final double _least, _most;

  /// The upper edge of the row: where the finger wants it, and where it is.
  double _wanted, _at;
  late final _ticker = Ticker(_scroll);
  Duration _time = Duration.zero;

  /// How fast the page goes for each point the finger is too far, and at most, in points a second.
  static const _speed = 14.0, _fastest = 1600.0;

  void _place(DragUpdateDetails finger) {
    final to = _wanted.clamp(_least, _most);
    _row.update(DragUpdateDetails(globalPosition: finger.globalPosition, sourceTimeStamp: finger.sourceTimeStamp, delta: Offset(0, to - _at)));
    _at = to;
  }

  @override
  void update(DragUpdateDetails details) {
    _wanted += details.delta.dy;
    _place(details);
    if (_wanted == _at || _ticker.isActive) return;
    _time = Duration.zero;
    _ticker.start();
  }

  void _scroll(Duration time) {
    final seconds = (time - _time).inMicroseconds / Duration.microsecondsPerSecond, beyond = _wanted - _at;
    _time = time;
    // The rows have moved since the last frame: another one may be below the held one now.
    _row.update(DragUpdateDetails(globalPosition: Offset(0, _at)));
    if (beyond == 0 || (beyond > 0 ? _page.pixels >= _page.maxScrollExtent : _page.pixels <= _page.minScrollExtent)) return _ticker.stop();
    final by = (beyond * _speed).clamp(-_fastest, _fastest) * seconds;
    _page.jumpTo((_page.pixels + by).clamp(_page.minScrollExtent, _page.maxScrollExtent));
  }

  @override
  void end(DragEndDetails details) {
    _ticker.dispose();
    _row.end(details);
  }

  @override
  void cancel() {
    _ticker.dispose();
    _row.cancel();
  }
}

/// Begins to drag a row of a list at once, and gives the drag to [hold].
class HoldListener extends ReorderableDragStartListener {
  const HoldListener({required super.index, required super.child, required this.hold, super.key});
  final Drag Function(Drag row) hold;

  @override
  MultiDragGestureRecognizer createRecognizer() => _Holding(hold);
}

class _Holding extends ImmediateMultiDragGestureRecognizer {
  _Holding(this._hold);
  final Drag Function(Drag row) _hold;

  @override
  set onStart(GestureMultiDragStartCallback? start) => super.onStart = start == null
      ? null
      : (at) {
          final row = start(at);
          return row == null ? null : _hold(row);
        };
}

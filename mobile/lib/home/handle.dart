import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';

/// Lets its child be dragged at once, before the page begins to scroll. With a keyboard, the arrow keys do the same.
class Handle extends StatefulWidget {
  const Handle({
    required this.child,
    required this.onStart,
    required this.onMove,
    required this.onEnd,
    required this.onKey,
    this.radius = BorderRadius.zero,
    super.key,
  });
  final Widget child;

  /// These get points of the screen.
  final ValueChanged<Offset> onStart, onMove;
  final VoidCallback onEnd;

  /// Gets -1 for back or up, 1 for on or down.
  final ValueChanged<int> onKey;
  final BorderRadius radius;

  @override
  State<Handle> createState() => _HandleState();
}

class _HandleState extends State<Handle> implements Drag {
  bool _focused = false;
  Offset _at = Offset.zero;

  @override
  void update(DragUpdateDetails details) => widget.onMove(details.globalPosition);
  @override
  void end(DragEndDetails details) => widget.onEnd();
  @override
  void cancel() => widget.onEnd();

  KeyEventResult _key(FocusNode _, KeyEvent event) {
    if (event is KeyUpEvent) return KeyEventResult.ignored;
    final by = switch (event.logicalKey) {
      LogicalKeyboardKey.arrowLeft || LogicalKeyboardKey.arrowUp => -1,
      LogicalKeyboardKey.arrowRight || LogicalKeyboardKey.arrowDown => 1,
      _ => 0,
    };
    if (by == 0) return KeyEventResult.ignored;
    widget.onKey(by);
    return KeyEventResult.handled;
  }

  @override
  Widget build(BuildContext context) => Focus(
    onKeyEvent: _key,
    onFocusChange: (on) => setState(() => _focused = on && FocusManager.instance.highlightMode == FocusHighlightMode.traditional),
    child: Listener(
      onPointerDown: (e) => _at = e.position,
      child: RawGestureDetector(
        behavior: HitTestBehavior.opaque,
        excludeFromSemantics: true,
        gestures: {
          ImmediateMultiDragGestureRecognizer: GestureRecognizerFactoryWithHandlers<ImmediateMultiDragGestureRecognizer>(
            ImmediateMultiDragGestureRecognizer.new,
            (recognizer) => recognizer
              ..gestureSettings = const DeviceGestureSettings(touchSlop: 6)
              ..onStart = (_) {
                widget.onStart(_at);
                return this;
              },
          ),
        },
        child: DecoratedBox(
          position: DecorationPosition.foreground,
          decoration: _focused
              ? BoxDecoration(
                  border: Border.all(color: context.palette.text, width: sizes.focusWidth, strokeAlign: BorderSide.strokeAlignOutside),
                  borderRadius: widget.radius,
                )
              : const BoxDecoration(),
          child: widget.child,
        ),
      ),
    ),
  );
}

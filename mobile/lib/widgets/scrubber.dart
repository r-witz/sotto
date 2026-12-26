import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';

/// A horizontal slider with a round knob. Pressing anywhere on it moves the knob there at once.
///
/// It draws itself again when [value] says so, without building anything.
class Scrubber extends StatefulWidget {
  const Scrubber({required this.value, required this.onChanged, required this.onDone, required this.label, required this.say, this.step = .05, super.key});

  /// From 0 to 1.
  final ValueNotifier<double> value;

  /// While the finger moves, and when it leaves.
  final ValueChanged<double> onChanged, onDone;

  /// What it changes, and how a value is read aloud.
  final String label;
  final String Function(double value) say;

  /// How far a screen reader or an arrow key moves it.
  final double step;

  @override
  State<Scrubber> createState() => _ScrubberState();
}

class _ScrubberState extends State<Scrubber> {
  static const _knob = 13.0;
  bool _focused = false;

  double _at(Offset place) => ((place.dx) / context.size!.width).clamp(0.0, 1.0);
  void _move(double to) {
    widget.value.value = to;
    widget.onChanged(to);
  }

  void _nudge(double by) {
    final to = (widget.value.value + by).clamp(0.0, 1.0);
    _move(to);
    widget.onDone(to);
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Semantics(
      slider: true,
      label: widget.label,
      value: widget.say(widget.value.value),
      increasedValue: widget.say((widget.value.value + widget.step).clamp(0, 1)),
      decreasedValue: widget.say((widget.value.value - widget.step).clamp(0, 1)),
      onIncrease: () => _nudge(widget.step),
      onDecrease: () => _nudge(-widget.step),
      child: Focus(
        onFocusChange: (focused) => setState(() => _focused = focused),
        onKeyEvent: (_, key) {
          if (key is KeyUpEvent) return KeyEventResult.ignored;
          final by = switch (key.logicalKey) {
            LogicalKeyboardKey.arrowLeft => -widget.step,
            LogicalKeyboardKey.arrowRight => widget.step,
            _ => 0.0,
          };
          if (by == 0) return KeyEventResult.ignored;
          _nudge(by);
          return KeyEventResult.handled;
        },
        child: RawGestureDetector(
          behavior: HitTestBehavior.opaque,
          gestures: {
            // Eager, so that the page behind never takes the finger away.
            _SlideRecognizer: GestureRecognizerFactoryWithHandlers<_SlideRecognizer>(_SlideRecognizer.new, (r) {
              r
                ..onMove = ((place) => _move(_at(place)))
                ..onEnd = (() => widget.onDone(widget.value.value));
            }),
          },
          child: SizedBox(
            height: 28,
            width: double.infinity,
            child: RepaintBoundary(
              child: CustomPaint(painter: _ScrubberPainter(widget.value, context.accent.line, palette.track, _focused ? palette.text : null, _knob)),
            ),
          ),
        ),
      ),
    );
  }
}

/// Follows one finger from the moment it touches.
class _SlideRecognizer extends OneSequenceGestureRecognizer {
  ValueChanged<Offset>? onMove;
  VoidCallback? onEnd;

  @override
  void addAllowedPointer(PointerDownEvent event) {
    startTrackingPointer(event.pointer, event.transform);
    resolve(GestureDisposition.accepted);
    onMove?.call(event.localPosition);
  }

  @override
  void handleEvent(PointerEvent event) {
    if (event is PointerMoveEvent) onMove?.call(event.localPosition);
    if (event is PointerUpEvent || event is PointerCancelEvent) {
      onEnd?.call();
      stopTrackingPointer(event.pointer);
    }
  }

  @override
  String get debugDescription => 'slide';
  @override
  void didStopTrackingLastPointer(int pointer) {}
}

class _ScrubberPainter extends CustomPainter {
  _ScrubberPainter(this.value, this.color, this.track, this.focus, this.knob) : super(repaint: value);
  final ValueNotifier<double> value;
  final Color color, track;
  final Color? focus;
  final double knob;

  static const _thick = 5.0, _round = Radius.circular(3);

  @override
  void paint(Canvas canvas, Size size) {
    final middle = size.height / 2, x = size.width * value.value, centre = Offset(x, middle);
    canvas
      ..drawRRect(RRect.fromLTRBR(0, middle - _thick / 2, size.width, middle + _thick / 2, _round), Paint()..color = track)
      ..drawRRect(RRect.fromLTRBR(0, middle - _thick / 2, x, middle + _thick / 2, _round), Paint()..color = color)
      ..drawCircle(
        centre + const Offset(0, 1),
        knob / 2,
        Paint()
          ..color = const Color.from(alpha: .4, red: 0, green: 0, blue: 0)
          ..maskFilter = const MaskFilter.blur(BlurStyle.normal, 2),
      )
      ..drawCircle(centre, knob / 2, Paint()..color = const Color(0xffffffff));
    if (focus case final colour?) {
      canvas.drawCircle(
        centre,
        knob / 2 + 4,
        Paint()
          ..color = colour
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2,
      );
    }
  }

  @override
  bool shouldRepaint(_ScrubberPainter old) => value != old.value || color != old.color || track != old.track || focus != old.focus;
}

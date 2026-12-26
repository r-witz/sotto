import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Sotto;

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/format.dart';
import '../shared/texts.dart';
import '../widgets/small_segments.dart';
import '../widgets/words.dart';

/// Ten bands to drag up and down, and a few curves to begin with.
class Equaliser extends StatefulWidget {
  const Equaliser({super.key});
  @override
  State<Equaliser> createState() => _EqualiserState();
}

const _presets = {
  Texts.equaliserFlat: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
  Texts.equaliserBass: [7, 6, 5, 3, 1, 0, 0, 0, 0, 0],
  Texts.equaliserWarm: [3, 4, 3, 2, 1, 0, -1, -2, -3, -3],
  Texts.equaliserVoice: [-5, -4, -2, 1, 3, 4, 4, 2, 0, -2],
  Texts.equaliserBright: [-1, -1, 0, 0, 0, 1, 2, 4, 5, 6],
};

/// How far a band goes up and down, in decibels.
const _most = 12;

/// The gains in whole decibels, as the app shows them.
List<int> gainsOf(Sotto sotto) => [for (final gain in sotto.equaliser) gain.round()];

/// The name of the curve in use.
String equaliserName(Sotto sotto) {
  final gains = gainsOf(sotto);
  return _presets.entries.where((p) => listEquals(p.value, gains)).firstOrNull?.key ?? Texts.equaliserCustom;
}

class _EqualiserState extends State<Equaliser> {
  static const _hertz = ['31', '62', '125', '250', '500', '1k', '2k', '4k', '8k', '16k'];

  /// How far a finger may be from a knob to take it. Everywhere else it scrolls the page.
  static const _reach = 26.0;

  late final Sotto _sotto = Music.of(context).sotto;
  late List<int> _gains = gainsOf(_sotto);
  int? _held;
  double _grip = 0; // from the knob to the finger that holds it

  void _set(List<int> gains) {
    if (listEquals(gains, _gains)) return;
    setState(() => _gains = gains);
    _sotto.equaliser = [for (final gain in gains) gain.toDouble()];
  }

  void _setBand(int band, int gain) {
    final to = gain.clamp(-_most, _most);
    if (to == 0 && _gains[band] != 0) unawaited(HapticFeedback.selectionClick());
    _set([..._gains]..[band] = to);
  }

  /// Where a gain stands, from 0 at the top to 1.
  static double _placeOf(num gain) => .5 - gain / _most * .42;

  int? _bandAt(Offset at, Size size, PointerDeviceKind kind) {
    final band = (at.dx / size.width * _gains.length).floor().clamp(0, _gains.length - 1);
    // A mouse does not scroll by dragging, so it can take a band anywhere.
    return kind == PointerDeviceKind.mouse || (at.dy - _placeOf(_gains[band]) * size.height).abs() <= _reach ? band : null;
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Panel(
      color: palette.card,
      radius: BorderRadius.circular(sizes.cardRadius),
      shadows: palette.shadowCard,
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Padding(
              padding: const EdgeInsets.symmetric(horizontal: 4),
              child: SmallSegments(
                names: _presets.keys.toList(),
                chosen: _presets.values.toList().indexWhere((gains) => listEquals(gains, _gains)),
                onChoose: (i) => _set(_presets.values.elementAt(i)),
                label: Texts.settingsEqualiserPreset,
                type: types.equaliserPreset,
                even: true,
              ),
            ),
            const SizedBox(height: 20),
            LayoutBuilder(builder: (context, room) => _plot(context, Size(room.maxWidth, sizes.equaliserHeight))),
          ],
        ),
      ),
    );
  }

  Widget _plot(BuildContext context, Size size) {
    final palette = context.palette, wide = size.width / _gains.length;
    return SizedBox(
      width: size.width,
      child: Column(
        children: [
          RawGestureDetector(
            behavior: HitTestBehavior.opaque,
            excludeFromSemantics: true,
            gestures: {
              _BandRecognizer: GestureRecognizerFactoryWithHandlers<_BandRecognizer>(_BandRecognizer.new, (r) {
                r
                  ..takes = ((at, kind) => _bandAt(at, size, kind) != null)
                  ..onStart = (at, kind) {
                    final band = _bandAt(at, size, kind)!;
                    _grip = at.dy - _placeOf(_gains[band]) * size.height;
                    setState(() => _held = band);
                  }
                  ..onMove = ((at) => _setBand(_held!, ((.5 - (at.dy - _grip) / size.height) / .42 * _most).round()))
                  ..onEnd = () => setState(() => _held = null);
              }),
            },
            child: SizedBox.fromSize(
              size: size,
              child: Stack(
                clipBehavior: Clip.none,
                children: [
                  Positioned.fill(
                    child: RepaintBoundary(
                      child: CustomPaint(
                        painter: _CurvePainter(
                          places: [for (final gain in _gains) _placeOf(gain)],
                          grid: palette.line,
                          zero: palette.track,
                          line: _gains.any((g) => g != 0) ? context.accent.line : palette.text3,
                          area: _gains.any((g) => g != 0) ? context.accent.line.withValues(alpha: .16) : null,
                        ),
                      ),
                    ),
                  ),
                  for (final (i, gain) in _gains.indexed)
                    Positioned(
                      left: (i + .5) * wide - 22,
                      top: _placeOf(gain) * size.height - 22,
                      width: 44,
                      height: 44,
                      child: _Knob(
                        name: _hertz[i].endsWith('k')
                            ? Texts.equaliserBandThousand(int.parse(_hertz[i].substring(0, _hertz[i].length - 1)))
                            : Texts.equaliserBand(_hertz[i]),
                        gain: gain,
                        held: _held == i,
                        onChange: (to) => _setBand(i, to),
                      ),
                    ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 9),
          ExcludeSemantics(
            child: Row(
              children: [
                for (final hertz in _hertz)
                  Expanded(
                    child: Words.line(hertz, types.equaliserLabel, color: palette.text2, align: TextAlign.center, largest: 1.3),
                  ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

/// The knob of one band. It shows its value while it is held or has the focus.
class _Knob extends StatefulWidget {
  const _Knob({required this.name, required this.gain, required this.held, required this.onChange});
  final String name;
  final int gain;
  final bool held;
  final ValueChanged<int> onChange;

  @override
  State<_Knob> createState() => _KnobState();
}

class _KnobState extends State<_Knob> {
  bool _focused = false;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, held = widget.held, most = widget.gain == _most, least = widget.gain == -_most;
    return Semantics(
      slider: true,
      label: widget.name,
      value: Format.decibels(widget.gain),
      increasedValue: most ? null : Format.decibels(widget.gain + 1),
      decreasedValue: least ? null : Format.decibels(widget.gain - 1),
      onIncrease: most ? null : () => widget.onChange(widget.gain + 1),
      onDecrease: least ? null : () => widget.onChange(widget.gain - 1),
      excludeSemantics: true,
      child: Focus(
        onFocusChange: (focused) => setState(() => _focused = focused),
        onKeyEvent: (_, key) {
          if (key is KeyUpEvent) return KeyEventResult.ignored;
          final by = switch (key.logicalKey) {
            LogicalKeyboardKey.arrowUp || LogicalKeyboardKey.arrowRight => 1,
            LogicalKeyboardKey.arrowDown || LogicalKeyboardKey.arrowLeft => -1,
            _ => 0,
          };
          if (by == 0) return KeyEventResult.ignored;
          widget.onChange(widget.gain + by);
          return KeyEventResult.handled;
        },
        child: Stack(
          alignment: Alignment.center,
          clipBehavior: Clip.none,
          children: [
            if (_focused)
              SizedBox.square(
                dimension: sizes.equaliserKnob * 1.25 + 10,
                child: DecoratedBox(
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    border: Border.all(color: context.accent.line, width: sizes.focusWidth),
                  ),
                ),
              ),
            AnimatedScale(
              scale: held || _focused ? 1.25 : 1,
              duration: Motion.of(context, Times.press),
              child: Panel(
                color: palette.knob,
                radius: Panel.round,
                shadows: palette.shadowEqualiserKnob,
                child: SizedBox.square(dimension: sizes.equaliserKnob),
              ),
            ),
            Positioned(
              bottom: 22 + sizes.equaliserKnob / 2 + 11,
              child: IgnorePointer(
                child: AnimatedOpacity(
                  opacity: held || _focused ? 1 : 0,
                  duration: Motion.fadeOf(context, Times.quick),
                  child: DecoratedBox(
                    decoration: BoxDecoration(color: palette.text, borderRadius: BorderRadius.circular(8)),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                      child: Words(Format.decibels(widget.gain), types.equaliserValue, color: palette.page),
                    ),
                  ),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

/// A smooth line through all bands.
class _CurvePainter extends CustomPainter {
  const _CurvePainter({required this.places, required this.grid, required this.zero, required this.line, required this.area});
  final List<double> places;
  final Color grid, zero, line;

  /// Fills what lies between the line and zero. null: all bands are at zero.
  final Color? area;

  @override
  void paint(Canvas canvas, Size size) {
    final wide = size.width / places.length, middle = size.height / 2;
    for (var i = 0; i < places.length; i++) {
      canvas.drawRect(Rect.fromLTWH((i + .5) * wide - .5, 0, 1, size.height), Paint()..color = grid);
    }
    canvas.drawRect(Rect.fromLTWH(0, middle - .5, size.width, 1), Paint()..color = zero);
    final points = [
      Offset(0, places.first * size.height),
      for (final (i, place) in places.indexed) Offset((i + .5) * wide, place * size.height),
      Offset(size.width, places.last * size.height),
    ];
    final curve = Path()..moveTo(points.first.dx, points.first.dy);
    for (var i = 0; i < points.length - 1; i++) {
      final before = points[i == 0 ? 0 : i - 1], from = points[i], to = points[i + 1], after = points[i + 2 < points.length ? i + 2 : i + 1];
      final a = from + (to - before) / 6, b = to - (after - from) / 6;
      curve.cubicTo(a.dx, a.dy, b.dx, b.dy, to.dx, to.dy);
    }
    if (area case final area?) {
      canvas.drawPath(
        Path.from(curve)
          ..lineTo(size.width, middle)
          ..lineTo(0, middle)
          ..close(),
        Paint()..color = area,
      );
    }
    canvas.drawPath(
      curve,
      Paint()
        ..color = line
        ..style = PaintingStyle.stroke
        ..strokeWidth = 2.5,
    );
  }

  @override
  bool shouldRepaint(_CurvePainter old) => !listEquals(places, old.places) || grid != old.grid || zero != old.zero || line != old.line || area != old.area;
}

/// Follows a finger that lands on a knob from its first moment, and leaves all others to the page.
class _BandRecognizer extends OneSequenceGestureRecognizer {
  late bool Function(Offset at, PointerDeviceKind kind) takes;
  late void Function(Offset at, PointerDeviceKind kind) onStart;
  late ValueChanged<Offset> onMove;
  late VoidCallback onEnd;
  bool _follows = false;

  /// A second finger does nothing here, as one knob is held at a time.
  @override
  bool isPointerAllowed(PointerDownEvent event) => !_follows && super.isPointerAllowed(event) && takes(event.localPosition, event.kind);

  @override
  void addAllowedPointer(PointerDownEvent event) {
    _follows = true;
    startTrackingPointer(event.pointer, event.transform);
    resolve(GestureDisposition.accepted);
    onStart(event.localPosition, event.kind);
  }

  @override
  void handleEvent(PointerEvent event) {
    if (event is PointerMoveEvent) onMove(event.localPosition);
    if (event is PointerUpEvent || event is PointerCancelEvent) {
      onEnd();
      stopTrackingPointer(event.pointer);
    }
  }

  @override
  String get debugDescription => 'band';
  @override
  void didStopTrackingLastPointer(int pointer) => _follows = false;
}

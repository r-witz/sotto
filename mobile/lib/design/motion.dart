import 'package:flutter/widgets.dart';

import '../shared/tokens.dart';

/// How things move. Short and quiet.
abstract final class Motion {
  static final ease = _curve(Curve4.standard), fade = _curve(Curve4.fade), bars = _curve(Curve4.bars);
  static Curve _curve(List<double> c) => Cubic(c[0], c[1], c[2], c[3]);

  /// [time], or nothing when the system asks for less motion. For everything that moves or grows.
  static Duration of(BuildContext context, Duration time) => MediaQuery.disableAnimationsOf(context) ? Duration.zero : time;

  /// [time] for something that only fades, which is short when the system asks for less motion.
  static Duration fadeOf(BuildContext context, Duration time) => MediaQuery.disableAnimationsOf(context) && time > _short ? _short : time;
  static const _short = Duration(milliseconds: 150);
}

import 'package:flutter/widgets.dart';

import '../shared/tokens.dart';

/// The type of the design for a phone.
const types = Types.phone;

extension StyleOfType on TypeStyle {
  static final _made = <(TypeStyle, bool), TextStyle>{};

  /// This type as a text style of Flutter. [bold]: the user has asked the phone for bold text.
  TextStyle inColor(Color color, {bool bold = false}) => (_made[(this, bold)] ??= TextStyle(
    fontFamily: 'Inter',
    fontSize: size,
    height: lineHeight / size,
    leadingDistribution: TextLeadingDistribution.even,
    // The font has an axis for the weight, and one for the size at which it is read, which browsers set by themselves.
    fontVariations: [FontVariation('wght', bold ? (weight + 200).clamp(400, 900) : weight), FontVariation('opsz', size.clamp(14, 32))],
    letterSpacing: letterSpacing,
    wordSpacing: wordSpacing,
    fontFeatures: tabular ? const [FontFeature.tabularFigures()] : null,
    decoration: TextDecoration.none,
  )).copyWith(color: color);
}

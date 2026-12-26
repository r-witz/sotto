import 'package:flutter/widgets.dart';

import '../music/looks.dart';
import '../shared/tokens.dart';

export '../shared/tokens.dart' show Effects, Palette, Shade, Sizes, Times;

/// The sizes of the design for a phone.
const sizes = Sizes.phone;

extension PaletteOfApp on Palette {
  static Palette of({required bool light, required bool contrast}) =>
      light ? (contrast ? Palette.lightContrast : Palette.light) : (contrast ? Palette.darkContrast : Palette.dark);

  bool get isLight => identical(this, Palette.light) || identical(this, Palette.lightContrast);

  /// The accent while no cover gives one.
  Accent get neutral => Accent(fill: neutralFill, line: text, text: text, onFill: neutralOnFill);
}

/// The colours at this place in the tree: the theme and the accent of the cover that lights the page.
class Tint extends InheritedWidget {
  const Tint({required this.palette, required this.accent, required super.child, super.key});
  final Palette palette;
  final Accent accent;

  static Tint of(BuildContext context) => context.dependOnInheritedWidgetOfExactType<Tint>()!;

  @override
  bool updateShouldNotify(Tint old) => palette != old.palette || accent != old.accent;
}

extension TintOfContext on BuildContext {
  Palette get palette => Tint.of(this).palette;
  Accent get accent => Tint.of(this).accent;
}

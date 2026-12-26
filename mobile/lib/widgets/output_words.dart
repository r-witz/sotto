import 'package:sotto/sotto.dart' show Output, OutputType;

import '../shared/format.dart';
import '../shared/texts.dart';
import 'glyph.dart';

extension OutputWords on Output {
  String get title => id.isEmpty ? Texts.outputSystem : name;

  /// What a list says below the name.
  String get detail => !present
      ? Texts.outputMissing
      : id.isEmpty
      ? (name.isEmpty ? '' : Texts.outputSystemNow(name))
      : (rate == 0 || bits == 0 ? '' : Texts.pathUpTo('$bits/${Format.kilohertz(rate)}'));

  IconShape get icon => switch (type) {
    OutputType.usb => SottoIcons.usb,
    OutputType.builtIn => SottoIcons.phone,
    OutputType.bluetooth || OutputType.screen => SottoIcons.speaker,
    OutputType.other => id.isEmpty ? SottoIcons.phone : SottoIcons.speaker,
  };
}

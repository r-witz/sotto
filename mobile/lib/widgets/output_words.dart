import 'package:sotto/sotto.dart' show Output, OutputType, Sotto;

import '../shared/format.dart';
import '../shared/texts.dart';
import 'glyph.dart';

/// The outputs that the user can choose from. None when there is no choice: a single device is the same as that of the system.
List<Output> outputChoice(Sotto sotto) {
  final all = sotto.outputs;
  return all.where((o) => o.id.isNotEmpty).length > 1 || (sotto.output?.id ?? '').isNotEmpty ? all : const [];
}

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

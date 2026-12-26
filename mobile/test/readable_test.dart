// Names on covers can be read, whatever the cover is. The cases are the same for all apps.
import 'dart:convert';
import 'dart:io';
import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:sotto_app/shared/tokens.dart' show Fades;
import 'package:sotto_app/widgets/readable.dart';

/// The opacity of a gradient at a place between 0 and 1.
double opacity(List<(double, double)> steps, double at) {
  final next = steps.indexWhere((step) => step.$1 > at);
  if (next < 0) return steps.last.$2;
  final (to, b) = steps[next];
  final (from, a) = next == 0 ? (0.0, b) : steps[next - 1];
  return a + (b - a) * (at - from) / (to - from);
}

/// The luminance of a tile whose cover is [grey] at this place, at a height between 0 and 1.
double veiled(double grey, double down, {required bool wide}) {
  final shade = opacity(Fades.tileShade, down), shown = opacity(wide ? Fades.wideTileBlur : Fades.tileBlur, down);
  double part(int dark) => (grey * (1 - shown) + (grey * (1 - shade) + dark * shade) * shown) / 255;
  return Color.from(alpha: 1, red: part(8), green: part(8), blue: part(10)).computeLuminance();
}

void main() {
  final cases = jsonDecode(File('lib/shared/names-on-covers.json').readAsStringSync()) as List;
  for (final (i, each) in cases.indexed) {
    final [width, height, top, bottom, smallTop, smallBottom, grey, share, more] = [for (final n in each as List) (n as num).toDouble()];
    test('case ${i + 1}: $width x $height, the name from $top to $bottom, $share of the cover is $grey', () {
      double ground(double across, double down) => veiled(across < share ? grey : 0, down, wide: width > height * 1.2);
      expect(moreShade(ground, [(top / height, bottom / height), if (smallBottom > 0) (smallTop / height, smallBottom / height)]), closeTo(more, .005));
    });
  }
}

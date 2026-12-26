import 'dart:math' as math;

/// How much darker than in the mockup a pale cover has to be behind a name, so that white text can be read on it.
///
/// The rule and the cases that test it are the same in all apps: design/shared/README.md, "Names on covers".
///
/// [ground] is the luminance of the finished tile at a place between 0 and 1. [texts] are the tops and bottoms of the name and of the small line below it,
/// as shares of the height. The answer is the opacity of one more shade, 0 for most covers.
double moreShade(double Function(double across, double down) ground, List<(double, double)> texts) {
  var more = 0.0;
  for (final (i, (top, bottom)) in texts.indexed) {
    final places = [
      for (var y = 0; y < _down; y++)
        for (var x = 0; x < _across; x++) ground((x + .5) / _across, top + (bottom - top) * (y + .5) / _down),
    ]..sort();
    // The mean would miss a white patch behind one word.
    final bright = places[places.length * 9 ~/ 10];
    more = math.max(more, 1 - math.sqrt(_allowed[i] / math.max(bright, _allowed[i])));
  }
  return math.min(more, _most);
}

/// The additional shade begins so far above the name, as a share of the height of the tile.
const shadeRise = .2;

/// The most luminance behind the name (white, 3.5 to 1) and behind the small line (white of 86 %, 4.5 to 1).
const _allowed = [.25, .144];

/// More than this would make the lower edge darker than 80 %.
const _most = .44;

/// The ground of a text is looked at in so many places.
const _across = 24, _down = 12;

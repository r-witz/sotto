import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart';

/// The colours of the covers that were shown last. The library computes them; here they are only kept.
final class Looks {
  Looks(this._sotto);
  final Sotto _sotto;
  final _kept = <(int, bool), Look>{};
  static const _most = 6;

  /// The look of a cover, or null when it is not ready yet: ask again at [EventType.picture]. A cover that cannot be read gets the neutral look.
  Look? of(int cover, {required bool light}) {
    final key = (cover, light);
    var look = _kept.remove(key);
    if (look == null) {
      try {
        look = _sotto.look(cover, light: light);
      } on SottoException {
        look = _sotto.look(0, light: light);
      }
      if (look == null) return null;
      if (_kept.length >= _most) _kept.remove(_kept.keys.first);
    }
    return _kept[key] = look;
  }

  /// The pictures of these covers have changed. 0 stands for all.
  void forget(int cover) => _kept.removeWhere((key, _) => cover == 0 || key.$1 == cover);
}

/// The accent colours taken from a cover: [fill] for buttons with [onFill] on them, [line] for thin shapes, [text] for small text.
@immutable
final class Accent {
  const Accent({required this.fill, required this.line, required this.text, required this.onFill});
  Accent.of(Look look) : fill = _colour(look.fill), line = _colour(look.line), text = _colour(look.text), onFill = _colour(look.onFill);

  final Color fill, line, text, onFill;
  static Color _colour(int rgb) => Color(0xff000000 | rgb);

  static Accent lerp(Accent a, Accent b, double t) => Accent(
    fill: Color.lerp(a.fill, b.fill, t)!,
    line: Color.lerp(a.line, b.line, t)!,
    text: Color.lerp(a.text, b.text, t)!,
    onFill: Color.lerp(a.onFill, b.onFill, t)!,
  );

  @override
  bool operator ==(Object other) => other is Accent && other.fill == fill && other.line == line && other.text == text && other.onFill == onFill;
  @override
  int get hashCode => Object.hash(fill, line, text, onFill);
}

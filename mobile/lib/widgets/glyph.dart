import 'package:flutter/widgets.dart';

import '../shared/icons.dart';

export '../shared/icons.dart' show IconShape, SottoIcons;

/// Draws an icon of the design. It has no meaning for a screen reader: whatever it stands on says what it does.
class Glyph extends StatelessWidget {
  const Glyph(this.icon, {required this.size, required this.color, super.key});
  final IconShape icon;

  /// The height. Icons are square, except for the word mark.
  final double size;
  final Color color;

  @override
  Widget build(BuildContext context) => CustomPaint(size: Size(size * icon.width / icon.height, size), painter: _GlyphPainter(icon, color));
}

class _GlyphPainter extends CustomPainter {
  const _GlyphPainter(this.icon, this.color);
  final IconShape icon;
  final Color color;

  static final _paths = <IconLayer, Path>{};

  /// Reads the outline of a layer: M, L, C and Z with absolute coordinates, separated by spaces.
  static Path _read(IconLayer layer) {
    final path = Path()..fillType = layer.evenOdd ? PathFillType.evenOdd : PathFillType.nonZero, words = layer.path.split(' ');
    var i = 0;
    double next() => double.parse(words[i++]);
    while (i < words.length) {
      switch (words[i++]) {
        case 'M':
          path.moveTo(next(), next());
        case 'L':
          path.lineTo(next(), next());
        case 'C':
          path.cubicTo(next(), next(), next(), next(), next(), next());
        case 'Z':
          path.close();
      }
    }
    return path;
  }

  @override
  void paint(Canvas canvas, Size size) {
    // Strokes and fills overlap, so a translucent colour goes over the whole icon at once.
    final whole = color.a < 1, solid = whole ? color.withValues(alpha: 1) : color;
    whole ? canvas.saveLayer(Offset.zero & size, Paint()..color = Color.from(alpha: color.a, red: 0, green: 0, blue: 0)) : canvas.save();
    canvas.scale(size.height / icon.height);
    for (final layer in icon.layers) {
      final path = _paths[layer] ??= _read(layer), paint = Paint()..color = solid.withValues(alpha: layer.opacity);
      if (layer.fill) canvas.drawPath(path, paint);
      if (layer.strokeWidth == 0) continue;
      paint
        ..style = PaintingStyle.stroke
        ..strokeWidth = layer.strokeWidth
        ..strokeCap = StrokeCap.round
        ..strokeJoin = StrokeJoin.round;
      canvas.drawPath(path, paint);
    }
    canvas.restore();
  }

  @override
  bool shouldRepaint(_GlyphPainter old) => icon != old.icon || color != old.color;
}

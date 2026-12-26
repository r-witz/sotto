import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';

import '../shared/tokens.dart';

// Shadows as CSS defines them. Flutter's own BoxShadow spreads a blur differently, knows no inner shadows, and shines through a translucent box.

/// Draws the outer shadows of [box]. Unless it is [opaque], they are kept out of the box itself, as in CSS.
void paintOuterShadows(Canvas canvas, RRect box, List<Shade> shadows, {required bool opaque}) {
  if (!shadows.any((s) => !s.inset)) return;
  if (!opaque) {
    canvas
      ..save()
      ..clipPath(
        Path()
          ..fillType = PathFillType.evenOdd
          ..addRect(box.outerRect.inflate(80))
          ..addRRect(box),
      );
  }
  for (final s in shadows.reversed) {
    if (s.inset) continue;
    final paint = Paint()..color = s.color;
    if (s.blur > 0) paint.maskFilter = MaskFilter.blur(BlurStyle.normal, s.blur / 2);
    canvas.drawRRect(box.inflate(s.spread).shift(Offset(s.dx, s.dy)), paint);
  }
  if (!opaque) canvas.restore();
}

/// Draws the rings of [box], over what fills it.
void paintRings(Canvas canvas, RRect box, List<Shade> shadows) {
  for (final s in shadows.reversed) {
    if (s.inset) canvas.drawDRRect(box, box.deflate(s.spread), Paint()..color = s.color);
  }
}

/// A box with round corners and shadows as in CSS. Its content is not clipped.
class Panel extends SingleChildRenderObjectWidget {
  const Panel({required this.color, this.radius = BorderRadius.zero, this.shadows = const [], super.child, super.key});
  final Color color;
  final BorderRadius radius;
  final List<Shade> shadows;

  /// A radius that is always enough to make the ends round.
  static const round = BorderRadius.all(Radius.circular(9999));

  @override
  RenderObject createRenderObject(BuildContext context) => _RenderPanel(color, radius, shadows);
  @override
  void updateRenderObject(BuildContext context, RenderObject renderObject) => (renderObject as _RenderPanel).update(color, radius, shadows);
}

class _RenderPanel extends RenderProxyBox {
  _RenderPanel(this._color, this._radius, this._shadows);
  Color _color;
  BorderRadius _radius;
  List<Shade> _shadows;

  void update(Color color, BorderRadius radius, List<Shade> shadows) {
    if (color == _color && radius == _radius && identical(shadows, _shadows)) return;
    _color = color;
    _radius = radius;
    _shadows = shadows;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final box = _radius.toRRect(offset & size).scaleRadii();
    paintOuterShadows(context.canvas, box, _shadows, opaque: _color.a == 1);
    context.canvas.drawRRect(box, Paint()..color = _color);
    paintRings(context.canvas, box, _shadows);
    super.paint(context, offset);
  }
}

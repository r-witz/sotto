import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart' show Shade;
import '../design/shadow.dart';
import 'backdrop.dart';

/// Frosted glass without a live blur.
///
/// What moves behind the glass is not blurred in every frame, which is what makes lists stutter on phones. Instead the glass is opaque: it shows the
/// backdrop at its own place, which is blurred already, under the colour of the glass. The page then passes behind it unseen.
class Frost extends SingleChildRenderObjectWidget {
  const Frost({required this.color, this.radius = BorderRadius.zero, this.shadows = const [], this.veil, super.child, super.key});
  final Color color;
  final BorderRadius radius;
  final List<Shade> shadows;

  /// Something that lies between the page and the glass, such as the fade above the tabs: a gradient, and how far it reaches beyond the glass.
  final (Gradient, EdgeInsets)? veil;

  @override
  RenderObject createRenderObject(BuildContext context) => _RenderFrost(this, Behind.of(context), MediaQuery.sizeOf(context));
  @override
  void updateRenderObject(BuildContext context, RenderObject renderObject) =>
      (renderObject as _RenderFrost).update(this, Behind.of(context), MediaQuery.sizeOf(context));
}

class _RenderFrost extends RenderProxyBox {
  _RenderFrost(this._look, this._behind, this._screen);
  Frost _look;
  Behind _behind;
  Size _screen;

  /// "saturate(1.5)".
  static const _vivid = ColorFilter.matrix([
    1.3935, -.3575, -.036, 0, 0, //
    -.1065, 1.1425, -.036, 0, 0, //
    -.1065, -.3575, 1.464, 0, 0, //
    0, 0, 0, 1, 0, //
  ]);

  void update(Frost look, Behind behind, Size screen) {
    if (behind != _behind && attached) {
      _behind.removeListener(markNeedsPaint);
      behind.addListener(markNeedsPaint);
    }
    _look = look;
    _behind = behind;
    _screen = screen;
    markNeedsPaint();
  }

  @override
  void attach(PipelineOwner owner) {
    super.attach(owner);
    _behind.addListener(markNeedsPaint);
  }

  @override
  void detach() {
    _behind.removeListener(markNeedsPaint);
    super.detach();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final canvas = context.canvas, box = offset & size, edge = _look.radius.toRRect(box);
    paintOuterShadows(canvas, edge, _look.shadows, opaque: true);
    canvas.save();
    _look.radius == BorderRadius.zero ? canvas.clipRect(box) : canvas.clipRRect(edge);
    _behind.paint(canvas, box, localToGlobal(Offset.zero), _screen, filter: _vivid);
    if (_look.veil case (final gradient, final beyond)?) canvas.drawRect(box, Paint()..shader = gradient.createShader(beyond.inflateRect(box)));
    canvas
      ..drawRect(box, Paint()..color = _look.color)
      ..restore();
    paintRings(canvas, edge, _look.shadows);
    super.paint(context, offset);
  }
}

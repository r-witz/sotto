import 'dart:ui' as ui;

import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart' show CoverImage, EventType;

import '../design/palette.dart';
import '../music/music.dart';
import '../shared/tokens.dart' show Fades;
import 'artwork.dart';

/// Lies over an [Artwork], blurs and darkens its lower part, and draws its edge. So a white text can be read on any cover.
///
/// It is drawn into a picture once, because a blur in every frame would cost more than the rest of the page.
class Veil extends StatefulWidget {
  const Veil(this.art, {required this.radius, this.wide = false, super.key});
  final Art art;
  final double radius;

  /// For tiles that are wider than high. The blur begins further up.
  final bool wide;

  @override
  State<Veil> createState() => _VeilState();
}

class _VeilState extends State<Veil> {
  /// Enough for something that is blurred.
  static const _side = 96;

  late final _sotto = Music.of(context).sotto;
  late final _events = _sotto.events.listen((e) {
    if (e.type == EventType.covers && _ids.any(e.isAbout)) setState(_load);
  });
  final _streams = <(ImageStream, ImageStreamListener)>[];
  List<ui.Image?> _covers = const [];
  ui.Image? _baked;
  Size _size = Size.zero;

  List<int> get _ids {
    final (a, b, c, d) = widget.art.covers;
    return widget.art.isMosaic ? [a, b, c, d] : [if (a != 0) a];
  }

  @override
  void initState() {
    super.initState();
    _events;
    _load();
  }

  @override
  void didUpdateWidget(Veil old) {
    super.didUpdateWidget(old);
    if (old.art != widget.art) _load();
    if (old.wide != widget.wide) _forget();
  }

  void _load() {
    _stop();
    _forget();
    final ids = _ids;
    _covers = List.filled(ids.length, null);
    for (final (i, id) in ids.indexed) {
      final stream = CoverImage(_sotto, id, _side).resolve(ImageConfiguration.empty);
      final listener = ImageStreamListener((info, atOnce) {
        _covers[i]?.dispose();
        _covers[i] = info.image;
        if (atOnce) return _forget();
        // The parts of a mosaic come one after the other. One picture is enough for all of them.
        if (!_covers.contains(null)) setState(_forget);
      }, onError: (_, _) {});
      stream.addListener(listener);
      _streams.add((stream, listener));
    }
  }

  void _stop() {
    for (final (stream, listener) in _streams) {
      stream.removeListener(listener);
    }
    _streams.clear();
    for (final cover in _covers) {
      cover?.dispose();
    }
    _covers = const [];
  }

  void _forget() {
    _baked?.dispose();
    _baked = null;
  }

  @override
  void dispose() {
    _events.cancel();
    _stop();
    _forget();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => LayoutBuilder(
    builder: (context, room) {
      if (room.biggest != _size) _forget();
      _size = room.biggest;
      if (_size.isEmpty) return const SizedBox();
      return CustomPaint(
        size: _size,
        painter: _VeilPainter(_baked ??= _bake(_covers.contains(null) ? const [] : _covers, _size, wide: widget.wide), widget.radius, context.palette.tileEdge),
      );
    },
  );
}

ui.Image _bake(List<ui.Image?> covers, Size size, {required bool wide}) {
  final recorder = ui.PictureRecorder(), canvas = Canvas(recorder), all = Offset.zero & size;
  canvas.saveLayer(all, Paint());
  if (covers.isNotEmpty) {
    // The blurred cover is a little larger, so that its edges do not get pale.
    final place = Rect.fromLTRB(
      -Effects.tileBlurOverhang * size.width,
      -Effects.tileBlurOverhang * size.height,
      (1 + Effects.tileBlurOverhang) * size.width,
      (1 + Effects.tileBlurOverhang) * size.height,
    );
    canvas.saveLayer(
      place.inflate(3 * Effects.tileBlur),
      Paint()
        ..imageFilter = ui.ImageFilter.compose(
          outer: ColorFilter.matrix(_saturation(Effects.tileSaturation)),
          inner: ui.ImageFilter.blur(sigmaX: Effects.tileBlur, sigmaY: Effects.tileBlur, tileMode: TileMode.decal),
        ),
    );
    final parts = covers.length == 1
        ? [place]
        : [
            for (final y in [place.top, place.center.dy])
              for (final x in [place.left, place.center.dx]) Rect.fromLTWH(x, y, place.width / 2, place.height / 2),
          ];
    for (final (i, part) in parts.indexed) {
      paintImage(canvas: canvas, rect: part, image: covers[i]!, fit: BoxFit.cover);
    }
    canvas.restore();
  }
  LinearGradient down(List<(double, double)> steps, Color color) => LinearGradient(
    begin: Alignment.topCenter,
    end: Alignment.bottomCenter,
    colors: [for (final (_, alpha) in steps) color.withValues(alpha: alpha)],
    stops: [for (final (at, _) in steps) at],
  );
  canvas
    ..drawRect(all, Paint()..shader = down(Fades.tileShade, const Color(0xff08080a)).createShader(all))
    ..drawRect(
      all,
      Paint()
        ..blendMode = BlendMode.dstIn
        ..shader = down(wide ? Fades.wideTileBlur : Fades.tileBlur, const Color(0xff000000)).createShader(all),
    )
    ..restore();
  final picture = recorder.endRecording(), image = picture.toImageSync(size.width.ceil(), size.height.ceil());
  picture.dispose();
  return image;
}

/// "saturate()" of CSS.
List<double> _saturation(double s) {
  const r = .213, g = .715, b = .072;
  final t = 1 - s;
  return [r * t + s, g * t, b * t, 0, 0, r * t, g * t + s, b * t, 0, 0, r * t, g * t, b * t + s, 0, 0, 0, 0, 0, 1, 0];
}

class _VeilPainter extends CustomPainter {
  const _VeilPainter(this.image, this.radius, this.edge);
  final ui.Image image;
  final double radius;
  final Color edge;

  @override
  void paint(Canvas canvas, Size size) {
    final box = RRect.fromRectAndRadius(Offset.zero & size, Radius.circular(radius));
    final at = Matrix4.diagonal3Values(size.width / image.width, size.height / image.height, 1).storage;
    canvas
      ..drawRRect(box, Paint()..shader = ImageShader(image, TileMode.clamp, TileMode.clamp, at, filterQuality: FilterQuality.medium))
      ..drawDRRect(box, box.deflate(1), Paint()..color = edge);
  }

  @override
  bool shouldRepaint(_VeilPainter old) => image != old.image || radius != old.radius || edge != old.edge;
}

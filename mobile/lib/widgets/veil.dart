import 'dart:async';
import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart' show CoverImage, EventType;

import '../design/palette.dart';
import '../music/music.dart';
import '../shared/tokens.dart' show Fades;
import 'artwork.dart';
import 'readable.dart';

/// Lies over an [Artwork], blurs and darkens its lower part, and draws its edge. So a white text can be read on any cover.
///
/// The shade of the design is enough for most covers. A pale one gets more of it, where the [texts] stand: see [moreShade].
///
/// It is drawn into a picture once, because a blur in every frame would cost more than the rest of the page.
class Veil extends StatefulWidget {
  const Veil(this.art, {required this.radius, required this.texts, required this.about, this.wide = false, super.key});
  final Art art;
  final double radius;

  /// The keys of the name and of the small line below it.
  final List<GlobalKey> texts;

  /// Changes when these texts do.
  final Object about;

  /// For tiles that are wider than high. The blur begins further up.
  final bool wide;

  @override
  State<Veil> createState() => _VeilState();
}

class _VeilState extends State<Veil> {
  /// Enough for something that is blurred.
  static const _side = 96;

  /// What was found for the tiles that were shown: how much more shade, and from which height on. So a tile that comes back does not get darker once more.
  static final _found = <Object, (double, double)>{};
  static const _most = 500;

  late final _sotto = Music.of(context).sotto;
  late final _events = _sotto.events.listen((e) {
    if (e.type != EventType.covers || !_ids.any(e.isAbout)) return;
    _found.remove(_tile);
    _tile = null;
    setState(_load);
  });
  final _streams = <(ImageStream, ImageStreamListener)>[];
  List<ui.Image?> _covers = const [];
  ui.Image? _baked;
  Size _size = Size.zero;

  /// The tile that is being measured or was measured last.
  Object? _tile;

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
      final loaded = !_covers.contains(null), veil = _baked ??= _bake(loaded ? _covers : const [], _size, wide: widget.wide);
      final tile = (widget.art, _size, widget.about, MediaQuery.textScalerOf(context), context.palette, context.accent.fill), found = _found[tile];
      if (found == null && loaded && tile != _tile) {
        _tile = tile;
        final under = widget.art.liked ? context.accent.fill : Color.alphaBlend(context.palette.fill, context.palette.page);
        WidgetsBinding.instance.addPostFrameCallback((_) => _measure(tile, under));
      }
      return CustomPaint(size: _size, painter: _VeilPainter(veil, widget.radius, context.palette.tileEdge, found ?? (0, 0)));
    },
  );

  /// Looks at the finished tile where its texts stand. [under] is what can be seen without a cover.
  Future<void> _measure(Object tile, Color under) async {
    final veil = _baked;
    if (!mounted || tile != _tile || veil == null || _covers.contains(null)) return;
    final place = context.findRenderObject()!.parent, high = _size.height;
    final texts = [
      for (final key in widget.texts)
        if (key.currentContext?.findRenderObject() case final RenderBox text when text.hasSize)
          if (text.localToGlobal(Offset.zero, ancestor: place).dy case final top) (top / high, (top + text.size.height) / high),
    ];
    if (texts.isEmpty) return;
    final recorder = ui.PictureRecorder(), canvas = Canvas(recorder), all = Offset.zero & _size;
    canvas.drawRect(all, Paint()..color = under);
    _put(canvas, _covers, all);
    paintImage(canvas: canvas, rect: all, image: veil, fit: BoxFit.fill);
    final picture = recorder.endRecording(), image = picture.toImageSync(veil.width, veil.height), wide = image.width, rows = image.height;
    picture.dispose();
    final bytes = await image.toByteData();
    image.dispose();
    if (bytes == null) return;
    final more = moreShade((across, down) {
      final at = ((down * rows).floor().clamp(0, rows - 1) * wide + (across * wide).floor()) * 4;
      return Color.fromARGB(255, bytes.getUint8(at), bytes.getUint8(at + 1), bytes.getUint8(at + 2)).computeLuminance();
    }, texts);
    if (_found.length >= _most) _found.remove(_found.keys.first);
    _found[tile] = (more, texts.first.$1);
    if (mounted && more > 0) setState(() {});
  }
}

/// One cover fills the place, and four share it.
void _put(Canvas canvas, List<ui.Image?> covers, Rect place) {
  if (covers.length == 1) return paintImage(canvas: canvas, rect: place, image: covers.first!, fit: BoxFit.cover);
  for (final (i, cover) in covers.indexed) {
    final part = Rect.fromLTWH(i.isEven ? place.left : place.center.dx, i < 2 ? place.top : place.center.dy, place.width / 2, place.height / 2);
    paintImage(canvas: canvas, rect: part, image: cover!, fit: BoxFit.cover);
  }
}

/// The colour that darkens.
const _shade = Color(0xff08080a);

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
    _put(canvas, covers, place);
    canvas.restore();
  }
  LinearGradient down(List<(double, double)> steps, Color color) => LinearGradient(
    begin: Alignment.topCenter,
    end: Alignment.bottomCenter,
    colors: [for (final (_, alpha) in steps) color.withValues(alpha: alpha)],
    stops: [for (final (at, _) in steps) at],
  );
  canvas
    ..drawRect(all, Paint()..shader = down(Fades.tileShade, _shade).createShader(all))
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
  const _VeilPainter(this.image, this.radius, this.edge, this.more);
  final ui.Image image;
  final double radius;
  final Color edge;

  /// The additional shade, and the height at which it has all of its strength.
  final (double, double) more;

  @override
  void paint(Canvas canvas, Size size) {
    final box = RRect.fromRectAndRadius(Offset.zero & size, Radius.circular(radius));
    final (dark, from) = more;
    final at = Matrix4.diagonal3Values(size.width / image.width, size.height / image.height, 1).storage;
    canvas.drawRRect(box, Paint()..shader = ImageShader(image, TileMode.clamp, TileMode.clamp, at, filterQuality: FilterQuality.medium));
    if (dark > 0) {
      final gradient = LinearGradient(
        begin: Alignment.topCenter,
        end: Alignment.bottomCenter,
        colors: [
          _shade.withValues(alpha: 0),
          _shade.withValues(alpha: dark),
        ],
        stops: [math.max(0, from - shadeRise), from],
      );
      canvas.drawRRect(box, Paint()..shader = gradient.createShader(Offset.zero & size));
    }
    canvas.drawDRRect(box, box.deflate(1), Paint()..color = edge);
  }

  @override
  bool shouldRepaint(_VeilPainter old) => image != old.image || radius != old.radius || edge != old.edge || more != old.more;
}

import 'dart:async';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../music/music.dart';
import 'glyph.dart';
import 'rush.dart';

/// A cover, loaded at exactly the size at which it is drawn.
///
/// Until it is ready, the same cover from another place on the screen stands in for it. So a tile that grows into the cover of a page, or the small
/// player into the large one, never shows an empty square.
class Cover extends StatefulWidget {
  const Cover(
    this.cover, {
    this.radius = 0,
    this.round = false,
    this.shadows = const [],
    this.ring = true,
    this.resizes = false,
    this.corners,
    this.detail = 1,
    super.key,
  });

  /// The id of the cover. 0: there is none.
  final int cover;
  final double radius;

  /// The corners when they are not all alike, as in a part of a mosaic.
  final BorderRadius? corners;

  /// The share of the pixels that is loaded, for a cover of which hardly anything can be seen.
  final double detail;

  /// For artists.
  final bool round;
  final List<Shade> shadows;

  /// A hairline that separates a dark cover from a dark page.
  final bool ring;

  /// It changes its size in every frame, so it draws what is there already and does not ask for a picture of each size.
  final bool resizes;

  @override
  State<Cover> createState() => _CoverState();
}

const _appear = Duration(milliseconds: 200);

class _CoverState extends State<Cover> with SingleTickerProviderStateMixin {
  /// The covers that are on the screen, for [_standIn].
  static final _shown = <int, Set<_CoverState>>{};

  late final Sotto _sotto = Music.of(context).sotto;
  late final StreamSubscription<Event> _events;
  late final ValueNotifier<bool>? _rush = Rush.of(context);
  bool _waits = false;
  int _side = 0;
  ImageStream? _stream;
  ImageInfo? _image;
  ui.Image? _standIn;

  /// There is no picture, so nothing will come.
  bool _none = false;

  /// How much of a picture that came late can be seen. null: all of it.
  AnimationController? _fade;
  late final _listener = ImageStreamListener(
    _loaded,
    onError: (_, _) {
      if (_asking) _none = true; // known at once, in the middle of a layout that will draw it
      _loaded(null, _asking);
    },
  );
  bool _asking = false;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen((e) {
      if (e.type == EventType.covers && e.isAbout(widget.cover)) _load();
    });
    _rush?.addListener(_rests);
  }

  void _rests() {
    if (_waits && !_rush!.value) _load();
  }

  /// Called while laying out, when the size is known.
  void _fit(double side) {
    final pixels = (side * widget.detail * MediaQuery.devicePixelRatioOf(context)).round();
    if (pixels == _side || pixels == 0 || (widget.resizes && _side != 0)) return;
    _side = pixels;
    _load();
  }

  void _load() {
    if (_side == 0) return;
    _none = widget.cover == 0;
    if (_none) return _loaded(null, true);
    final image = CoverImage(_sotto, widget.cover, _side);
    _waits = (_rush?.value ?? false) && !PaintingBinding.instance.imageCache.containsKey(image);
    if (_waits) return;
    final stream = image.resolve(ImageConfiguration.empty);
    if (stream.key == _stream?.key) return;
    final before = _stream;
    _stream = stream;
    _asking = true;
    stream.addListener(_listener);
    _asking = false;
    before?.removeListener(_listener);
    if (_image == null && _standIn == null) {
      final other = _shown[widget.cover]?.where((c) => c._image != null).firstOrNull;
      _standIn = other?._image!.image.clone();
    }
  }

  void _loaded(ImageInfo? image, bool atOnce) {
    final appears = !atOnce && image != null && _image == null && _standIn == null;
    _image?.dispose();
    _image = image;
    _standIn?.dispose();
    _standIn = null;
    if (image != null) (_shown[widget.cover] ??= {}).add(this);
    if (atOnce || !mounted) return;
    if (appears) unawaited((_fade ??= AnimationController(vsync: this, duration: _appear)).forward(from: 0));
    setState(() => _none = image == null);
  }

  void _leave(int cover) {
    final all = _shown[cover];
    if (all == null) return;
    all.remove(this);
    if (all.isEmpty) _shown.remove(cover);
  }

  @override
  void didUpdateWidget(Cover old) {
    super.didUpdateWidget(old);
    if (old.cover == widget.cover) return;
    _leave(old.cover);
    // Until the new cover is there, nothing is better than the wrong one.
    _stream?.removeListener(_listener);
    _stream = null;
    _loaded(null, true);
    _load();
  }

  @override
  void dispose() {
    unawaited(_events.cancel());
    _rush?.removeListener(_rests);
    _fade?.dispose();
    _leave(widget.cover);
    _stream?.removeListener(_listener);
    _image?.dispose();
    _standIn?.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => LayoutBuilder(
    builder: (context, room) {
      final side = room.biggest.shortestSide;
      _fit(room.biggest.longestSide);
      final box = _CoverBox(
        image: _image?.image ?? _standIn,
        corners: widget.corners ?? BorderRadius.circular(widget.round ? side / 2 : widget.radius),
        empty: context.palette.fill,
        shadows: widget.shadows,
        ring: widget.ring ? context.palette.coverEdge : null,
        shown: _fade,
      );
      if (!_none) return box;
      return Stack(
        fit: StackFit.expand,
        children: [
          box,
          Center(
            child: Glyph(SottoIcons.music, size: side * (side > 200 ? .34 : .46), color: context.palette.text3),
          ),
        ],
      );
    },
  );
}

class _CoverBox extends LeafRenderObjectWidget {
  const _CoverBox({required this.image, required this.corners, required this.empty, required this.shadows, required this.ring, required this.shown});
  final ui.Image? image;
  final BorderRadius corners;
  final Color empty;
  final List<Shade> shadows;
  final Color? ring;
  final Animation<double>? shown;

  @override
  RenderObject createRenderObject(BuildContext context) => _RenderCover(this);
  @override
  void updateRenderObject(BuildContext context, RenderObject renderObject) => (renderObject as _RenderCover).look = this;
}

/// Draws the picture as the colour of a rounded square. That needs no clipping, which would cost more than the picture itself.
class _RenderCover extends RenderBox {
  _RenderCover(this._look);
  _CoverBox _look;
  set look(_CoverBox to) {
    final from = _look;
    if (from.shown != to.shown && attached) {
      from.shown?.removeListener(markNeedsPaint);
      to.shown?.addListener(markNeedsPaint);
    }
    _look = to;
    if (from.image != to.image || from.corners != to.corners || from.empty != to.empty || from.shadows != to.shadows || from.ring != to.ring) markNeedsPaint();
  }

  @override
  void attach(PipelineOwner owner) {
    super.attach(owner);
    _look.shown?.addListener(markNeedsPaint);
  }

  @override
  void detach() {
    _look.shown?.removeListener(markNeedsPaint);
    super.detach();
  }

  @override
  bool get sizedByParent => true;
  @override
  Size computeDryLayout(BoxConstraints constraints) => constraints.biggest;
  @override
  bool hitTestSelf(Offset position) => true;

  @override
  void paint(PaintingContext context, Offset offset) {
    final canvas = context.canvas, place = offset & size, box = _look.corners.toRRect(place), image = _look.image;
    paintOuterShadows(canvas, box, _look.shadows, opaque: image != null);
    final paint = Paint(), shown = _look.shown?.value ?? 1.0;
    if (image == null || shown < 1) canvas.drawRRect(box, Paint()..color = _look.empty);
    if (image != null) {
      paint.color = Color.from(alpha: shown, red: 0, green: 0, blue: 0);
      // In a box that is not square, the middle of the cover is seen.
      final scale = size.longestSide / image.width;
      final at = Matrix4.identity()
        ..translateByDouble(place.center.dx - image.width * scale / 2, place.center.dy - image.height * scale / 2, 0, 1)
        ..scaleByDouble(scale, scale, 1, 1);
      paint.shader = ImageShader(image, TileMode.clamp, TileMode.clamp, at.storage, filterQuality: FilterQuality.medium);
      canvas.drawRRect(box, paint);
    }
    if (_look.ring case final ring?) canvas.drawDRRect(box, box.deflate(1), Paint()..color = ring);
  }
}

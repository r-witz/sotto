import 'dart:async';
import 'dart:ui' as ui;

import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../music/looks.dart';
import '../music/music.dart';
import 'bake.dart';

/// What lies behind the pages now: a picture as large as the screen, and while it changes the one before it.
final class Behind extends ChangeNotifier {
  ui.Image? _old, _new;
  double _shown = 1; // how much of the new one

  void _change(ui.Image image) {
    _old?.dispose();
    _old = _new;
    _new = image;
    _shown = _old == null ? 1 : 0;
    notifyListeners();
  }

  void _fade(double shown) {
    _shown = shown;
    if (shown == 1) {
      _old?.dispose();
      _old = null;
    }
    notifyListeners();
  }

  /// Draws the part of it that belongs at [place] on the screen of size [screen], moved so that it lands in [box].
  void paint(Canvas canvas, Rect box, Offset place, Size screen, {ColorFilter? filter}) {
    for (final (image, alpha) in [(_old, 1.0), (_new, _shown)]) {
      if (image == null || alpha == 0) continue;
      final x = image.width / screen.width, y = image.height / screen.height;
      canvas.drawImageRect(
        image,
        Rect.fromLTWH(place.dx * x, place.dy * y, box.width * x, box.height * y),
        box,
        Paint()
          ..filterQuality = FilterQuality.low
          ..colorFilter = filter
          ..color = Color.from(alpha: alpha, red: 0, green: 0, blue: 0),
      );
    }
  }

  @override
  void dispose() {
    _old?.dispose();
    _new?.dispose();
    super.dispose();
  }

  static Behind of(BuildContext context) => context.dependOnInheritedWidgetOfExactType<_BehindScope>()!.behind;
}

class _BehindScope extends InheritedWidget {
  const _BehindScope({required this.behind, required super.child});
  final Behind behind;
  @override
  bool updateShouldNotify(_BehindScope old) => behind != old.behind;
}

/// Shows the light of a cover behind [child], and gives the child the accent of the same cover. Both change slowly when the cover does.
class Backdrop extends StatefulWidget {
  const Backdrop({required this.cover, required this.kind, required this.child, super.key});
  final int cover;
  final BackdropKind kind;
  final Widget child;

  @override
  State<Backdrop> createState() => _BackdropState();
}

class _BackdropState extends State<Backdrop> with TickerProviderStateMixin {
  final _behind = Behind();
  late final AnimationController _fade = AnimationController(vsync: this)..addListener(() => _behind._fade(Motion.fade.transform(_fade.value)));
  late final StreamSubscription<Event> _events;
  Accent? _accent;
  (int, BackdropKind, Palette, Size)? _wanted, _baked;

  @override
  void initState() {
    super.initState();
    _events = Music.of(context).sotto.events.listen((e) {
      final cover = widget.cover;
      if (e.type == EventType.covers && e.isAbout(cover)) _baked = null;
      if ((e.type == EventType.picture || e.type == EventType.covers) && _baked != _wanted && e.isAbout(cover)) setState(_bake);
    });
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _bake();
  }

  @override
  void didUpdateWidget(Backdrop old) {
    super.didUpdateWidget(old);
    _bake();
  }

  void _bake() {
    final palette = context.palette, wanted = (widget.cover, widget.kind, palette, MediaQuery.sizeOf(context));
    if (wanted.$4.isEmpty || wanted == _baked) return;
    _wanted = wanted;
    final look = Music.of(context).looks.of(widget.cover, light: palette.isLight);
    if (look == null) return; // an event follows
    _accent = Accent.of(look);
    final light = look.toImage();
    light is ui.Image ? _change(light, look.opacity, wanted) : unawaited(light.then((l) => _change(l, look.opacity, wanted)));
  }

  void _change(ui.Image light, double opacity, (int, BackdropKind, Palette, Size) wanted) {
    if (!mounted || wanted != _wanted || wanted == _baked) return light.dispose();
    final before = _baked;
    _baked = wanted;
    _behind._change(bakeBackdrop(light: light, opacity: opacity, palette: wanted.$3, kind: wanted.$2, size: wanted.$4));
    light.dispose();
    // Only another cover comes slowly. After a turn of the phone or a change of the theme the old picture does not fit any more.
    final slowly = before != null && before.$3 == wanted.$3 && before.$4 == wanted.$4;
    _fade.duration = slowly ? Motion.fadeOf(context, Times.backdrop) : Duration.zero;
    unawaited(_fade.forward(from: 0));
  }

  @override
  void dispose() {
    unawaited(_events.cancel());
    _fade.dispose();
    _behind.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => _BehindScope(
    behind: _behind,
    child: Stack(
      fit: StackFit.expand,
      children: [
        RepaintBoundary(child: CustomPaint(painter: _BehindPainter(_behind, context.palette.page), isComplex: true)),
        TweenAnimationBuilder<Accent>(
          tween: _AccentTween(_accent ?? context.palette.neutral),
          duration: Motion.fadeOf(context, Times.accent),
          curve: Motion.fade,
          builder: (context, accent, child) => Tint(palette: context.palette, accent: accent, child: child!),
          child: widget.child,
        ),
      ],
    ),
  );
}

class _AccentTween extends Tween<Accent> {
  _AccentTween(Accent end) : super(end: end);
  @override
  Accent lerp(double t) => Accent.lerp(begin!, end!, t);
}

class _BehindPainter extends CustomPainter {
  _BehindPainter(this.behind, this.page) : super(repaint: behind);
  final Behind behind;
  final Color page;

  @override
  void paint(Canvas canvas, Size size) {
    if (behind._new == null) canvas.drawRect(Offset.zero & size, Paint()..color = page);
    behind.paint(canvas, Offset.zero & size, Offset.zero, size);
  }

  @override
  bool shouldRepaint(_BehindPainter old) => behind != old.behind || page != old.page;
}

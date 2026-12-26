import 'dart:math' as math;

import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show PlayerState, Sotto;

import '../music/beat.dart';
import '../music/music.dart';

/// Something thin that grows while the track plays. It draws itself again only when it has grown by a pixel of the screen.
class ProgressLine extends StatelessWidget {
  const ProgressLine({required this.color, required this.track, required this.height, super.key});
  final Color color, track;
  final double height;

  @override
  Widget build(BuildContext context) => SizedBox(
    height: height,
    child: _Line(
      music: Music.of(context),
      color: color,
      track: track,
      ratio: MediaQuery.devicePixelRatioOf(context),
      moves: TickerMode.valuesOf(context).enabled,
    ),
  );
}

class _Line extends LeafRenderObjectWidget {
  const _Line({required this.music, required this.color, required this.track, required this.ratio, required this.moves});
  final Music music;
  final Color color, track;
  final double ratio;
  final bool moves;
  @override
  RenderObject createRenderObject(BuildContext context) => _RenderLine(this);
  @override
  void updateRenderObject(BuildContext context, RenderObject renderObject) => (renderObject as _RenderLine).update(this);
}

class _RenderLine extends RenderBox {
  _RenderLine(this._look);
  _Line _look;

  Beat get _beat => _look.music.beat;
  PlayerState get _player => _look.music.player.value;

  void update(_Line look) {
    _look = look;
    _restart();
    markNeedsPaint();
  }

  /// The time in which the line grows by one pixel.
  Duration get _pixel => pixelTime(_player, size.width * _look.ratio);

  void _restart() {
    if (!attached || !hasSize) return;
    _look.moves ? _beat.add(markNeedsPaint, _pixel) : _beat.remove(markNeedsPaint);
  }

  void _changed() {
    _restart();
    markNeedsPaint();
  }

  @override
  void attach(PipelineOwner owner) {
    super.attach(owner);
    _look.music.player.addListener(_changed);
    _restart();
  }

  @override
  void detach() {
    _look.music.player.removeListener(_changed);
    _beat.remove(markNeedsPaint);
    super.detach();
  }

  @override
  bool get isRepaintBoundary => true;
  @override
  void performLayout() {
    size = constraints.biggest;
    _restart();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final all = offset & size, round = Radius.circular(math.min(1, size.height / 2)), length = _player.length.inMicroseconds;
    final part = length == 0 ? 0.0 : (Sotto.positionOf(_player).inMicroseconds / length).clamp(0.0, 1.0);
    context.canvas
      ..drawRRect(RRect.fromRectAndRadius(all, round), Paint()..color = _look.track)
      ..drawRRect(RRect.fromRectAndRadius(Rect.fromLTWH(all.left, all.top, all.width * part, all.height), round), Paint()..color = _look.color);
  }
}

/// How long a track takes to move a line of [pixels] by one of them. Never so short that it would keep the screen busy.
Duration pixelTime(PlayerState player, double pixels) {
  if (pixels <= 0) return const Duration(seconds: 1);
  return Duration(microseconds: (player.length.inMicroseconds / pixels).round().clamp(100000, 1000000));
}

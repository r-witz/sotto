import 'dart:math' as math;

import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';

import 'package:sotto/sotto.dart' show PlayerState;

import '../design/motion.dart';
import '../design/palette.dart';
import '../music/beat.dart';
import '../music/music.dart';

/// The three small bars beside the track that plays. They move while it does, in small steps, because every step is a frame that costs battery.
class Bars extends StatelessWidget {
  const Bars({this.color, super.key}) : size = 12, _waiting = false;

  /// Bars that move while the user waits for something.
  const Bars.waiting({this.size = 12, this.color, super.key}) : _waiting = true;
  final Color? color;
  final double size;
  final bool _waiting;

  @override
  Widget build(BuildContext context) {
    final music = Music.of(context), still = MediaQuery.disableAnimationsOf(context) || !TickerMode.valuesOf(context).enabled; // on a hidden tab
    return _BarsBox(
      color: color ?? context.accent.line,
      side: size,
      player: _waiting ? null : music.player,
      beat: still ? null : (_waiting ? music.waiting : music.beat),
    );
  }
}

class _BarsBox extends LeafRenderObjectWidget {
  const _BarsBox({required this.color, required this.side, required this.player, required this.beat});
  final Color color;
  final double side;

  /// null: they do not depend on what plays.
  final ValueNotifier<PlayerState>? player;
  final Beat? beat;
  @override
  RenderObject createRenderObject(BuildContext context) => _RenderBars(color, side, player, beat);
  @override
  void updateRenderObject(BuildContext context, RenderObject renderObject) => (renderObject as _RenderBars).update(color, beat);
}

class _RenderBars extends RenderBox {
  _RenderBars(this._color, this._side, this._player, this._beat);
  Color _color;
  final double _side;
  final ValueNotifier<PlayerState>? _player;
  Beat? _beat;
  double _time = .25; // in seconds; one round takes one

  static const _step = Duration(milliseconds: 83);

  void update(Color color, Beat? beat) {
    if (beat != _beat && attached) {
      _beat?.remove(_move);
      beat?.add(_move, _step);
    }
    _beat = beat;
    if (color == _color) return;
    _color = color;
    markNeedsPaint();
  }

  void _move() {
    _time = (_time + _step.inMilliseconds / 1000) % 1;
    markNeedsPaint();
  }

  @override
  void attach(PipelineOwner owner) {
    super.attach(owner);
    _player?.addListener(markNeedsPaint);
    _beat?.add(_move, _step);
  }

  @override
  void detach() {
    _player?.removeListener(markNeedsPaint);
    _beat?.remove(_move);
    super.detach();
  }

  @override
  bool get isRepaintBoundary => true;
  @override
  bool get sizedByParent => true;
  @override
  Size computeDryLayout(BoxConstraints constraints) => constraints.constrain(Size.square(_side));

  @override
  void paint(PaintingContext context, Offset offset) {
    final gap = _side < 20 ? 2.0 : 3.0, rests = _player != null && !_player.value.playing, wide = (size.width - 2 * gap) / 3, paint = Paint()..color = _color;
    for (final (i, ahead) in const [0.0, .4, .7].indexed) {
      final t = (_time + ahead) % 1, up = rests ? 0.0 : Motion.bars.transform(1 - (2 * t - 1).abs());
      final high = math.max(size.height * (.3 + .7 * up), wide);
      final bar = Rect.fromLTWH(offset.dx + i * (wide + gap), offset.dy + size.height - high, wide, high);
      context.canvas.drawRRect(RRect.fromRectAndRadius(bar, const Radius.circular(1)), paint);
    }
  }
}

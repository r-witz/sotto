import 'package:flutter/foundation.dart';
import 'package:flutter/gestures.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart' show Times;
import '../pages/pages.dart';
import 'place.dart';

/// Something that Back closes before it leaves a page. [ends]: it is also closed when the user goes to another tab.
typedef Step = ({VoidCallback close, bool ends});

/// The route of a [Place].
///
/// Pages have no background of their own, because one backdrop lies behind all of them. So they cannot slide over each other: one fades out while the
/// next one fades in, and the cover that was pressed grows into the cover of the page. While the user pulls a page back with a finger, on Android as on
/// iOS, it follows the finger a bit and gives way to the page below.
final class PlaceRoute extends PageRoute<void> {
  PlaceRoute(this.place);
  final Place place;

  /// The tag of the page's own cover, for [CoverHero].
  final cover = Object();

  /// What Back closes before it leaves this page, the last one first: see BackStep.
  final steps = <Step>[];

  /// While there is something to close, a finger cannot pull the page away.
  @override
  bool get popGestureEnabled => steps.isEmpty && super.popGestureEnabled;

  static PlaceRoute? of(BuildContext context) => ModalRoute.of(context) as PlaceRoute?;

  @override
  Color? get barrierColor => null;
  @override
  String? get barrierLabel => null;
  @override
  bool get maintainState => true;
  @override
  bool get opaque => true;
  @override
  Duration get transitionDuration => navigator == null ? Times.coverMove : Motion.fadeOf(navigator!.context, Times.coverMove);

  @override
  Widget buildPage(BuildContext context, Animation<double> animation, Animation<double> secondaryAnimation) =>
      Semantics(scopesRoute: true, explicitChildNodes: true, child: pageOf(place));

  @override
  Widget buildTransitions(BuildContext context, Animation<double> animation, Animation<double> secondaryAnimation, Widget child) => _Pull(
    route: this,
    child: _Fade(own: animation, next: secondaryAnimation, pulled: () => navigator?.userGestureInProgress ?? false, child: child),
  );
}

/// Draws a page while it comes, goes or makes room for another one.
class _Fade extends AnimatedWidget {
  _Fade({required this.own, required this.next, required this.pulled, required this.child}) : super(listenable: Listenable.merge([own, next]));
  final Animation<double> own, next;
  final bool Function() pulled;
  final Widget child;

  /// The part of the time in which pages fade. The cover flies a bit longer.
  static final _part = Interval(0, .62, curve: Motion.ease);

  @override
  Widget build(BuildContext context) {
    final byHand = pulled();
    final here = byHand ? own.value : _part.transform(own.value), covered = byHand ? next.value : _part.transform(next.value);
    // One page has gone before the other is clearly there, so that two texts never lie over each other.
    final alpha = ((here - .35) / .65).clamp(0.0, 1.0) * (1 - covered / .65).clamp(0.0, 1.0);
    final shift = byHand ? (1 - own.value) * MediaQuery.sizeOf(context).width * .5 : 0.0;
    return Transform.translate(
      offset: Offset(shift, 0),
      child: Opacity(opacity: alpha, child: child),
    );
  }
}

/// The swipe from the left edge of iOS. Android has its own gesture for this: see back.dart.
class _Pull extends StatefulWidget {
  const _Pull({required this.route, required this.child});
  final PlaceRoute route;
  final Widget child;

  @override
  State<_Pull> createState() => _PullState();
}

class _PullState extends State<_Pull> {
  static const _edge = 24.0;
  late final _drag = HorizontalDragGestureRecognizer(debugOwner: this)
    ..onStart = _start
    ..onUpdate = _update
    ..onEnd = ((end) => _finish(end.velocity.pixelsPerSecond.dx))
    ..onCancel = (() => _finish(0));
  double? _at;

  bool get _can => widget.route.popGestureEnabled;

  void _start(DragStartDetails _) {
    _at = 1;
    widget.route.handleStartBackGesture(progress: 1);
  }

  void _update(DragUpdateDetails move) {
    if (_at == null) return;
    _at = (_at! - move.delta.dx / context.size!.width).clamp(0.0, 1.0);
    widget.route.handleUpdateBackGestureProgress(progress: _at!);
  }

  void _finish(double speed) {
    final at = _at;
    if (at == null) return;
    _at = null;
    speed > 300 || (speed > -300 && at < .5) ? widget.route.handleCommitBackGesture() : widget.route.handleCancelBackGesture();
  }

  @override
  void dispose() {
    _drag.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => defaultTargetPlatform != TargetPlatform.iOS
      ? widget.child
      : Stack(
          fit: StackFit.passthrough,
          children: [
            widget.child,
            PositionedDirectional(
              start: 0,
              top: 0,
              bottom: 0,
              width: _edge,
              child: Listener(
                behavior: HitTestBehavior.translucent,
                onPointerDown: (e) {
                  if (_can) _drag.addPointer(e);
                },
              ),
            ),
          ],
        );
}

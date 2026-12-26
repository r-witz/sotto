import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import 'artwork.dart';

/// A cover that moves and grows from one page to the next, when both pages show one with the same [tag].
class CoverHero extends StatelessWidget {
  const CoverHero({required this.tag, required this.picture, required this.radius, required this.shadows, super.key});
  final Object tag;
  final Art picture;
  final double radius;
  final List<Shade> shadows;

  /// Straight, not on the arc that Flutter would choose.
  static RectTween path(Rect? from, Rect? to) => RectTween(begin: from, end: to);

  static Widget _flying(BuildContext _, Animation<double> time, HeroFlightDirection way, BuildContext from, BuildContext to) {
    final a = (from.widget as Hero).child as Artwork, b = (to.widget as Hero).child as Artwork;
    // While going back, time runs from 1 to 0.
    final radius = way == HeroFlightDirection.push ? Tween(begin: a.radius, end: b.radius) : Tween(begin: b.radius, end: a.radius);
    return AnimatedBuilder(
      animation: time,
      builder: (context, _) => Artwork(
        b.picture,
        radius: radius.evaluate(CurvedAnimation(parent: time, curve: Motion.ease)),
        shadows: b.shadows,
        resizes: true,
      ),
    );
  }

  @override
  Widget build(BuildContext context) => Hero(
    tag: tag,
    transitionOnUserGestures: true,
    curve: _Follow(Navigator.maybeOf(context)),
    createRectTween: path,
    flightShuttleBuilder: _flying,
    child: Artwork(picture, radius: radius, shadows: shadows),
  );
}

/// The curve of the flight. Under a finger there is none, so that the cover stays with it.
class _Follow extends Curve {
  const _Follow(this._navigator);
  final NavigatorState? _navigator;

  @override
  double transformInternal(double t) => _navigator?.userGestureInProgress ?? false ? t : Motion.ease.transform(t);
}

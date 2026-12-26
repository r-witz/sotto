import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import 'cover.dart';

/// Which two covers look out behind the cover of a playlist. Those that are not on its front come first. 0: none.
({int near, int far}) platesOf(List<int> covers) {
  int at(int i) => i < covers.length ? covers[i] : 0;
  int first(int a, int b, int c) => a != 0 ? a : (b != 0 ? b : c);
  return (near: first(at(4), at(1), at(0)), far: first(at(5), at(2), at(0)));
}

/// Puts two more covers behind [child], the cover of a playlist, so that it looks like a stack.
class Plates extends StatelessWidget {
  const Plates({required this.covers, required this.child, this.large = false, super.key});
  final List<int> covers;
  final Widget child;

  /// As on the page of a playlist.
  final bool large;

  @override
  Widget build(BuildContext context) {
    if (covers.isEmpty) return child;
    final palette = context.palette, plates = platesOf(covers), radius = BorderRadius.circular(large ? sizes.stackRadiusLarge : sizes.stackRadius);
    Widget plate(int cover, Color veil, double inset, double rise, double side) => Positioned(
      left: side * inset,
      top: -rise,
      width: side * (1 - 2 * inset),
      // Only the upper edge looks out. The rest would be drawn for nothing.
      height: side * .3,
      child: ClipRect(
        clipper: const _Upper(),
        child: OverflowBox(
          alignment: Alignment.topCenter,
          minHeight: 0,
          maxHeight: double.infinity,
          child: SizedBox.square(
            dimension: side * (1 - 2 * inset),
            child: Panel(
              color: palette.page, // solid, because a missing cover lets through what is behind it
              radius: radius,
              shadows: palette.shadowStack,
              child: DecoratedBox(
                position: DecorationPosition.foreground,
                decoration: BoxDecoration(color: veil, borderRadius: radius),
                child: Cover(cover, corners: radius, ring: false, detail: .25),
              ),
            ),
          ),
        ),
      ),
    );
    return LayoutBuilder(
      builder: (context, room) {
        final side = room.biggest.shortestSide;
        return Stack(
          clipBehavior: Clip.none,
          fit: StackFit.expand,
          children: [
            plate(plates.far, palette.stackFar, sizes.stackFarInset, large ? sizes.stackFarRiseLarge : sizes.stackFarRise, side),
            plate(plates.near, palette.stackNear, sizes.stackNearInset, large ? sizes.stackNearRiseLarge : sizes.stackNearRise, side),
            // The front too. A bit smaller, so that no edge of it shows around a cover.
            Padding(
              padding: const EdgeInsets.all(1),
              child: DecoratedBox(
                decoration: BoxDecoration(color: palette.page, borderRadius: radius),
              ),
            ),
            child,
          ],
        );
      },
    );
  }
}

/// Leaves room at the top and at the sides for the hairline around a plate.
class _Upper extends CustomClipper<Rect> {
  const _Upper();
  @override
  Rect getClip(Size size) => Rect.fromLTRB(-2, -2, size.width + 2, size.height);
  @override
  bool shouldReclip(_Upper old) => false;
}

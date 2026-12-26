import 'package:flutter/widgets.dart';

/// Lists scroll as the phone does it: Android stretches them at the end, iOS lets them bounce. There are no scroll bars.
class Scrolling extends ScrollBehavior {
  const Scrolling();

  @override
  Widget buildScrollbar(BuildContext context, Widget child, ScrollableDetails details) => child;

  @override
  Widget buildOverscrollIndicator(BuildContext context, Widget child, ScrollableDetails details) => switch (getPlatform(context)) {
    TargetPlatform.android => StretchingOverscrollIndicator(axisDirection: details.direction, child: child),
    _ => child,
  };
}

import 'dart:math' as math;

import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import 'words.dart';

/// The height of something that is [height] high at the normal text size and holds lines of [texts] points in total.
///
/// When the user chooses larger text, the lines grow and the space around them stays.
///
/// [title] is the height of a line that takes a second one then: see [Words.title].
double scaled(BuildContext context, double height, {required double texts, double title = 0}) {
  final scaler = MediaQuery.textScalerOf(context);
  return height + math.max(0, scaler.scale(texts) - texts) + (isLarge(context) ? scaler.scale(title) : 0);
}

/// Whether the texts are so large that names do not fit any more where they usually do.
bool isLarge(BuildContext context) => MediaQuery.textScalerOf(context).scale(100) >= 140;

/// The heights of the small player and of the tabs.
double barHeight(BuildContext context) => scaled(context, sizes.bar, texts: 36);
double tabsHeight(BuildContext context) => scaled(context, sizes.tabBar, texts: 14);

/// How much higher both are together with larger text. What ends above them has to end that much sooner.
double dockGrowth(BuildContext context) => barHeight(context) + tabsHeight(context) - sizes.bar - sizes.tabBar;

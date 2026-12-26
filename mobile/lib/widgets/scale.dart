import 'dart:math' as math;

import 'package:flutter/widgets.dart';

/// The height of something that is [height] high at the normal text size and holds lines of [texts] points in total.
///
/// When the user chooses larger text, the lines grow and the space around them stays.
double scaled(BuildContext context, double height, {required double texts}) => height + math.max(0, MediaQuery.textScalerOf(context).scale(texts) - texts);

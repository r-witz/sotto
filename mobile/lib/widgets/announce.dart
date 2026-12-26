import 'dart:async';

import 'package:flutter/semantics.dart';
import 'package:flutter/widgets.dart';

/// Lets a screen reader say something. With [now] it interrupts what it is saying.
void announce(BuildContext context, String text, {bool now = false}) => unawaited(
  SemanticsService.sendAnnouncement(View.of(context), text, Directionality.of(context), assertiveness: now ? Assertiveness.assertive : Assertiveness.polite),
);

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../shared/tokens.dart' show TypeStyle;
import 'one_stop.dart';
import 'press.dart';
import 'words.dart';

/// A small row of choices in a card. Each is as wide as its text, unless [even].
class SmallSegments extends StatelessWidget {
  const SmallSegments({required this.names, required this.chosen, required this.onChoose, required this.label, this.type, this.even = false, super.key});
  final List<String> names;

  /// -1: none of them.
  final int chosen;
  final ValueChanged<int> onChoose;

  /// What is chosen, for screen readers.
  final String label;
  final TypeStyle? type;

  /// Whether they share the whole width.
  final bool even;

  @override
  Widget build(BuildContext context) {
    // Large texts do not fit into even parts, and take a second line.
    final palette = context.palette, even = this.even && MediaQuery.textScalerOf(context).scale(1) < 1.2;
    return Semantics(
      label: label,
      container: true,
      explicitChildNodes: true,
      child: OneStop(
        first: chosen < 0 ? 0 : chosen,
        child: Panel(
          color: palette.segment,
          radius: BorderRadius.circular(sizes.segmentRadius),
          shadows: palette.shadowSegment,
          child: Padding(
            padding: EdgeInsets.all(sizes.segmentPadding),
            child: even
                ? Row(children: [for (final (i, name) in names.indexed) Expanded(child: _item(context, i, name, even: true))])
                : Wrap(children: [for (final (i, name) in names.indexed) _item(context, i, name, even: false)]),
          ),
        ),
      ),
    );
  }

  Widget _item(BuildContext context, int i, String name, {required bool even}) {
    final palette = context.palette, on = i == chosen, radius = BorderRadius.circular(sizes.segmentItemRadius);
    return Press(
      onTap: () {
        if (on) return;
        HapticFeedback.selectionClick();
        onChoose(i);
      },
      selected: on,
      radius: radius,
      child: Stack(
        fit: even ? StackFit.passthrough : StackFit.loose,
        children: [
          Positioned.fill(
            child: AnimatedOpacity(
              opacity: on ? 1 : 0,
              duration: Motion.fadeOf(context, Times.segment),
              child: Panel(color: palette.on, radius: radius, shadows: palette.shadowSegmentOn),
            ),
          ),
          Padding(
            padding: EdgeInsets.symmetric(horizontal: even ? 4 : 12, vertical: even ? 6 : 5),
            child: Center(
              widthFactor: even ? null : 1,
              heightFactor: 1,
              child: Words.line(name, type ?? types.segmentSmall, color: on ? palette.text : palette.text2),
            ),
          ),
        ],
      ),
    );
  }
}

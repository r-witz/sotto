import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';

/// A row of choices of which one is chosen.
class Segments extends StatelessWidget {
  const Segments({required this.names, required this.chosen, required this.onChoose, super.key});
  final List<String> names;
  final int chosen;
  final ValueChanged<int> onChoose;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, inner = BorderRadius.circular(sizes.segmentItemRadius);
    return Panel(
      color: palette.segment,
      radius: BorderRadius.circular(sizes.segmentRadius),
      shadows: palette.shadowSegment,
      child: SizedBox(
        height: scaled(context, sizes.segmentHeight, texts: 20),
        child: Padding(
          padding: EdgeInsets.all(sizes.segmentPadding),
          child: Stack(
            fit: StackFit.expand,
            children: [
              AnimatedAlign(
                alignment: Alignment(names.length < 2 ? 0 : chosen / (names.length - 1) * 2 - 1, 0),
                duration: Motion.of(context, Times.segment),
                curve: Motion.ease,
                child: FractionallySizedBox(
                  widthFactor: 1 / names.length,
                  heightFactor: 1,
                  child: Panel(color: palette.on, radius: inner, shadows: palette.shadowSegmentOn),
                ),
              ),
              Row(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  for (final (i, name) in names.indexed)
                    Expanded(
                      child: Press(
                        onTap: () {
                          if (i == chosen) return;
                          HapticFeedback.selectionClick();
                          onChoose(i);
                        },
                        selected: i == chosen,
                        radius: inner,
                        child: Center(
                          // With large text the names get smaller before one of them is cut.
                          child: Padding(
                            padding: const EdgeInsets.symmetric(horizontal: 6),
                            child: FittedBox(
                              fit: BoxFit.scaleDown,
                              child: Words(name, types.segment, color: i == chosen ? palette.text : palette.text2),
                            ),
                          ),
                        ),
                      ),
                    ),
                ],
              ),
            ],
          ),
        ),
      ),
    );
  }
}

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import 'one_stop.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';

/// Choices beside each other, of which one is chosen. When the page is too narrow they take a second line.
class Chips extends StatelessWidget {
  const Chips({required this.names, required this.chosen, required this.onChoose, super.key});
  final List<String> names;
  final int chosen;
  final ValueChanged<int> onChoose;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, radius = BorderRadius.circular(sizes.chipRadius);
    return Padding(
      padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
      child: OneStop(
        first: chosen,
        child: Wrap(
          spacing: sizes.chipGap,
          runSpacing: sizes.chipGap,
          children: [
            for (final (i, name) in names.indexed)
              Press(
                onTap: () {
                  if (i == chosen) return;
                  HapticFeedback.selectionClick();
                  onChoose(i);
                },
                selected: i == chosen,
                radius: radius,
                child: Panel(
                  color: i == chosen ? palette.text : palette.card,
                  radius: radius,
                  shadows: i == chosen ? const [] : palette.shadowCard,
                  child: SizedBox(
                    height: scaled(context, sizes.chip, texts: 20),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 14),
                      child: Center(widthFactor: 1, child: Words.line(name, types.chip, color: i == chosen ? palette.page : palette.text)),
                    ),
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

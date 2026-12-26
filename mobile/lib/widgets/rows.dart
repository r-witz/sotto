import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import 'press.dart';
import 'words.dart';
import 'heading.dart';

/// A card with rows and a line between them, as in the settings.
class RowCard extends StatelessWidget {
  const RowCard({required this.rows, this.height, this.head, super.key});
  final List<Widget> rows;

  /// The least height of a row. Normally that of a setting.
  final double? height;

  /// Stands above the first row, without a line.
  final Widget? head;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, least = height ?? sizes.settingRow;
    return Panel(
      color: palette.card,
      radius: BorderRadius.circular(sizes.cardRadius),
      shadows: palette.shadowCard,
      child: Padding(
        padding: EdgeInsets.symmetric(horizontal: sizes.cardPaddingX, vertical: sizes.cardPaddingY),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            ?head,
            for (final (i, row) in rows.indexed) ...[
              // The line belongs to the row above it.
              ConstrainedBox(
                constraints: BoxConstraints(minHeight: i < rows.length - 1 ? least - 1 : least),
                child: row,
              ),
              if (i < rows.length - 1) const Line(),
            ],
          ],
        ),
      ),
    );
  }
}

/// A thin line between two rows.
class Line extends StatelessWidget {
  const Line({super.key});
  @override
  Widget build(BuildContext context) => SizedBox(height: 1, child: ColoredBox(color: context.palette.line));
}

/// The heading of a group inside a card, with something at its right.
class CardHead extends StatelessWidget {
  const CardHead(this.text, {this.end, super.key});
  final String text;
  final Widget? end;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.only(top: 8),
    child: ConstrainedBox(
      constraints: const BoxConstraints(minHeight: 32),
      child: Row(
        children: [
          Expanded(
            child: Heading(3, child: Words(text, types.groupTitle, color: context.palette.text2)),
          ),
          ?end,
        ],
      ),
    ),
  );
}

/// What stands in a row of a card: an icon, a title, a line below it, and something at the right.
class CardRow extends StatelessWidget {
  const CardRow({required this.title, this.detail = '', this.icon, this.end, this.danger = false, super.key});
  final String title, detail;
  final Widget? icon, end;

  /// Whether the detail says that something is wrong.
  final bool danger;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 8),
      child: Row(
        children: [
          if (icon != null) ...[icon!, const SizedBox(width: 14)],
          Expanded(
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Words(title, types.settingRow, color: palette.text, lines: 2),
                if (detail.isNotEmpty) Words(detail, types.settingDetail, color: danger ? palette.danger : palette.text2, lines: 2),
              ],
            ),
          ),
          if (end != null) ...[const SizedBox(width: 14), end!],
        ],
      ),
    );
  }
}

/// A row of which one in a card is chosen.
class ChoiceRow extends StatelessWidget {
  const ChoiceRow({required this.title, required this.detail, required this.icon, required this.chosen, required this.onTap, this.danger = false, super.key});
  final String title, detail;
  final Widget icon;
  final bool chosen, danger;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    selected: chosen,
    radius: BorderRadius.circular(sizes.menuItemRadius),
    child: MergeSemantics(
      child: CardRow(
        title: title,
        detail: detail,
        icon: icon,
        danger: danger,
        end: RadioMark(on: chosen),
      ),
    ),
  );
}

/// The round mark of a choice.
class RadioMark extends StatelessWidget {
  const RadioMark({required this.on, super.key});
  final bool on;

  @override
  Widget build(BuildContext context) => AnimatedContainer(
    duration: Motion.of(context, Times.segment),
    width: sizes.radio,
    height: sizes.radio,
    decoration: BoxDecoration(
      shape: BoxShape.circle,
      border: Border.all(color: on ? context.accent.line : context.palette.track, width: on ? sizes.radioOn : sizes.radioRing),
    ),
  );
}

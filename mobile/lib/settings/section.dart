import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import '../widgets/words.dart';
import '../widgets/heading.dart';

/// A part of the settings: a title and usually a card.
class SettingsSection extends StatelessWidget {
  const SettingsSection({required this.title, required this.child, this.detail = '', this.gap = 30, super.key});
  final String title, detail;
  final Widget child;

  /// The space above it.
  final double gap;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.only(top: gap),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Heading(
          2,
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.baseline,
            textBaseline: TextBaseline.alphabetic,
            spacing: 9,
            children: [
              Words(title, types.settingTitle, color: context.palette.text),
              if (detail.isNotEmpty) Flexible(child: Words.line(detail, types.textButton, color: context.palette.text2)),
            ],
          ),
        ),
        const SizedBox(height: 12),
        child,
      ],
    ),
  );
}

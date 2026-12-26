import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import 'words.dart';

/// Says that there is nothing here, and why or what to do about it.
class Empty extends StatelessWidget {
  const Empty({required this.title, this.detail = '', this.action, super.key});
  final String title, detail;
  final Widget? action;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.fromLTRB(24, 60, 24, 24),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Words(title, types.emptyTitle, color: context.palette.text),
        if (detail.isNotEmpty)
          Padding(
            padding: const EdgeInsets.only(top: 4),
            child: Words(detail, types.body, color: context.palette.text2),
          ),
        if (action != null) Padding(padding: const EdgeInsets.only(top: 20), child: action),
      ],
    ),
  );
}

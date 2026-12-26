import 'package:flutter/widgets.dart';

import '../design/styles.dart';
import '../shared/tokens.dart' show TypeStyle;
import 'words.dart';

/// One line that loses its middle when the room ends, because the end of a path says most.
class MiddleCut extends StatelessWidget {
  const MiddleCut(this.text, this.type, {required this.color, super.key});
  final String text;
  final TypeStyle type;
  final Color color;

  @override
  Widget build(BuildContext context) {
    final scaler = MediaQuery.textScalerOf(context), style = type.inColor(color, bold: MediaQuery.boldTextOf(context)), direction = Directionality.of(context);
    return LayoutBuilder(
      builder: (context, room) {
        final painter = TextPainter(textDirection: direction, textScaler: scaler, maxLines: 1), letters = text.characters;
        bool fits(String line) {
          painter
            ..text = TextSpan(text: line, style: style)
            ..layout();
          return painter.width <= room.maxWidth;
        }

        String keep(int count) => '${letters.take(count ~/ 2)}…${letters.takeLast(count - count ~/ 2)}';
        var line = text;
        if (!fits(text)) {
          var least = 0, most = letters.length;
          while (least < most) {
            final middle = (least + most + 1) ~/ 2;
            fits(keep(middle)) ? least = middle : most = middle - 1;
          }
          line = keep(least);
        }
        painter.dispose();
        return Semantics(
          label: text,
          excludeSemantics: true,
          child: Words.line(line, type, color: color),
        );
      },
    );
  }
}

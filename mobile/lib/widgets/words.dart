import 'package:flutter/rendering.dart';
import 'package:flutter/widgets.dart';

import 'package:sotto/sotto.dart' show Sotto;

import '../design/styles.dart';
import '../shared/tokens.dart';
import 'scale.dart';

/// A text in one of the styles of the design.
///
/// The letters stand on whole points, as in the browser in which the design was drawn. Flutter centres them exactly in their line, which makes them up
/// to one point lower or higher, and blurred on simple screens.
class Words extends StatelessWidget {
  const Words(this.text, this.type, {required this.color, this.lines, this.align = TextAlign.start, this.largest = double.infinity, super.key})
    : find = '',
      _grows = false;

  /// One line, cut off with "…" where the room ends.
  const Words.line(this.text, this.type, {required this.color, this.align = TextAlign.start, this.largest = double.infinity, this.find = '', super.key})
    : lines = 1,
      _grows = false;

  /// One line, or two when the user has chosen large text, so that not less can be read of a name.
  const Words.title(this.text, this.type, {required this.color, this.align = TextAlign.start, this.find = '', super.key})
    : lines = 1,
      largest = double.infinity,
      _grows = true;

  final String text;
  final TypeStyle type;
  final Color color;
  final int? lines;
  final bool _grows;
  final TextAlign align;

  /// What was searched for. The parts that match are bold.
  final String find;

  /// How much larger it gets at most when the user has chosen larger text. Only for places that cannot grow.
  final double largest;

  @override
  Widget build(BuildContext context) {
    final scaler = MediaQuery.textScalerOf(context).clamp(maxScaleFactor: largest), bold = MediaQuery.boldTextOf(context);
    final style = type.inColor(color, bold: bold), found = find.isEmpty ? const <(int, int)>[] : Sotto.highlight(text, find);
    return _Paragraph(
      text: found.isEmpty ? TextSpan(text: text, style: style) : TextSpan(style: style, children: _marked(found)),
      textAlign: align,
      textDirection: Directionality.of(context),
      maxLines: _grows && isLarge(context) ? 2 : lines,
      overflow: lines == null ? TextOverflow.clip : TextOverflow.ellipsis,
      textScaler: scaler,
      shift: _shift(scaler.scale(type.size), type.lineHeight / type.size),
    );
  }

  List<TextSpan> _marked(List<(int, int)> found) {
    final strong = TextStyle(fontVariations: [const FontVariation('wght', 700), FontVariation('opsz', type.size.clamp(14, 32))]);
    var at = 0;
    return [
      for (final (start, end) in found) ...[
        if (start > at) TextSpan(text: text.substring(at, start)),
        TextSpan(text: text.substring(start, at = end), style: strong),
      ],
      if (at < text.length) TextSpan(text: text.substring(at)),
    ];
  }

  /// From where Flutter puts the baseline to where a browser does.
  static double _shift(double size, double height) {
    const above = .96875, below = .2412; // the parts of the size that Inter's letters take above and below the baseline
    final line = size * height, up = (size * above).round(), down = (size * below).round();
    return up + ((line - up - down) / 2).floorToDouble() - ((line - size * (above + below)) / 2 + size * above);
  }
}

class _Paragraph extends RichText {
  _Paragraph({
    required super.text,
    required super.textAlign,
    required super.textDirection,
    required super.maxLines,
    required super.overflow,
    required super.textScaler,
    required this.shift,
  });
  final double shift;

  @override
  RenderParagraph createRenderObject(BuildContext context) => _RenderWords(
    text,
    shift,
    textAlign: textAlign,
    textDirection: textDirection!,
    overflow: overflow,
    textScaler: textScaler,
    maxLines: maxLines,
    locale: Localizations.maybeLocaleOf(context),
  );

  @override
  void updateRenderObject(BuildContext context, RenderParagraph renderObject) {
    super.updateRenderObject(context, renderObject);
    (renderObject as _RenderWords).shift = shift;
  }
}

class _RenderWords extends RenderParagraph {
  _RenderWords(
    super.text,
    this.shift, {
    required super.textAlign,
    required super.textDirection,
    required super.overflow,
    required super.textScaler,
    super.maxLines,
    super.locale,
  });

  /// It only changes together with the size of the text, which draws everything again.
  double shift;

  @override
  void paint(PaintingContext context, Offset offset) => super.paint(context, offset.translate(0, shift));
}

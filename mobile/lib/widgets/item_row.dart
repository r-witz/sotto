import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;

import '../app/nav.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import 'artwork.dart';
import 'buttons.dart';
import 'cover_hero.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';

/// A row with a small cover and two lines, and something at its right: what was played, found, or can be chosen.
class ItemRow extends StatefulWidget {
  const ItemRow({
    required this.art,
    required this.title,
    required this.detail,
    required this.onTap,
    this.label,
    this.onLongPress,
    this.end,
    this.checked,
    super.key,
  });
  final Art art;
  final String title, detail;

  /// Gets the row, whose cover can grow into that of a page.
  final ValueChanged<CoverSource>? onTap;
  final VoidCallback? onLongPress;

  /// What a screen reader says.
  final String? label;
  final Widget? end;

  /// Whether it is chosen, in a list where several can be.
  final bool? checked;

  /// The room between the edge of a row and its cover. A list moves that much closer to the edge of the page.
  static const inset = 10.0;

  static double height(BuildContext context) => scaled(context, sizes.rowRecent, texts: 38, title: types.recentTitle.lineHeight);

  @override
  State<ItemRow> createState() => _ItemRowState();
}

class _ItemRowState extends State<ItemRow> implements CoverSource {
  late Object _tag = this;

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, radius = widget.art.round ? sizes.rowRecentCover / 2 : sizes.rowRecentCoverRadius;
    return Press(
      onTap: widget.onTap == null ? null : () => widget.onTap!(this),
      onLongPress: widget.onLongPress,
      label: widget.label ?? '${widget.title}, ${widget.detail}',
      checked: widget.checked,
      highlight: palette.fill,
      radius: BorderRadius.circular(sizes.rowRecentRadius),
      child: SizedBox(
        height: ItemRow.height(context),
        child: Padding(
          // A button has its own room around it.
          padding: EdgeInsets.only(left: ItemRow.inset, right: widget.end is IconPress ? 0 : ItemRow.inset),
          child: w.Row(
            spacing: 14,
            children: [
              SizedBox.square(
                dimension: sizes.rowRecentCover,
                child: CoverHero(tag: _tag, picture: widget.art, radius: radius, shadows: const []),
              ),
              Expanded(
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Words.title(widget.title, types.recentTitle, color: palette.text),
                    if (widget.detail.isNotEmpty) Words.line(widget.detail, types.recentDetail, color: palette.text2),
                  ],
                ),
              ),
              ?widget.end,
            ],
          ),
        ),
      ),
    );
  }
}

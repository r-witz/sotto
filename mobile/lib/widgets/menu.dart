import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import 'artwork.dart';
import 'glyph.dart';
import 'layers.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';
import 'heading.dart';

/// Something in a menu.
@immutable
final class MenuItem {
  const MenuItem(IconShape this.icon, this.text, this.onTap, {this.danger = false}) : big = false, choice = false, on = false, detail = null, picture = null;

  /// One of those that stand beside each other at the top.
  const MenuItem.big(IconShape this.icon, this.text, this.onTap, {this.on = false}) : big = true, choice = false, danger = false, detail = null, picture = null;

  /// One of several, with a check mark when it is [on].
  const MenuItem.choice(this.text, this.onTap, {required this.on}) : big = false, choice = true, danger = false, icon = null, detail = null, picture = null;

  /// With a small cover, and [detail] below.
  const MenuItem.thing(Art this.picture, this.text, this.onTap, {required String this.detail})
    : big = false,
      choice = false,
      danger = false,
      on = false,
      icon = null;

  /// A line between the items.
  static const line = MenuItem._line();
  const MenuItem._line() : text = '', onTap = _nothing, big = false, choice = false, danger = false, on = false, icon = null, detail = null, picture = null;
  static void _nothing() {}

  final IconShape? icon;
  final Art? picture;
  final String text;
  final String? detail;

  /// Called after the menu has begun to close.
  final VoidCallback onTap;
  final bool big, on, danger, choice;
}

/// Shows a menu as a sheet: what it is about, the big items, then the others.
Future<void> showMenu(
  BuildContext context, {
  required List<MenuItem> items,
  Art picture = const Art(0),
  String title = '',
  String subtitle = '',
  String heading = '',
}) {
  HapticFeedback.selectionClick();
  return showSheet(context, (context, close) => _Menu(items: items, picture: picture, title: title, subtitle: subtitle, heading: heading, close: close));
}

class _Menu extends StatelessWidget {
  const _Menu({required this.items, required this.picture, required this.title, required this.subtitle, required this.heading, required this.close});
  final List<MenuItem> items;
  final Art picture;
  final String title, subtitle, heading;
  final VoidCallback close;

  void _choose(MenuItem item) {
    close();
    item.onTap();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, big = items.where((i) => i.big), rows = items.where((i) => !i.big).toList();
    final line = scaled(context, sizes.menuItem, texts: 20), thing = scaled(context, 53, texts: 37), choices = rows.any((i) => i.choice);
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (title.isNotEmpty) ...[
          Padding(
            padding: const EdgeInsets.fromLTRB(12, 4, 12, 14),
            child: MergeSemantics(
              child: Row(
                spacing: 12,
                children: [
                  SizedBox.square(dimension: sizes.menuCover, child: Artwork(picture, radius: 7, ring: false)),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Heading(1, child: Words.line(title, types.label, color: palette.text)),
                        Words.line(subtitle, types.queueHead, color: palette.text2),
                      ],
                    ),
                  ),
                ],
              ),
            ),
          ),
          SizedBox(height: 1, child: ColoredBox(color: palette.line)),
        ],
        if (heading.isNotEmpty)
          Padding(
            padding: choices ? const EdgeInsets.fromLTRB(10, 8, 10, 4) : const EdgeInsets.fromLTRB(12, 4, 12, 8),
            child: Heading(
              1,
              child: choices ? Words(heading, types.menuHeading, color: palette.text2) : Words(heading, types.menuTitle, color: palette.text),
            ),
          ),
        if (big.isNotEmpty)
          Padding(
            padding: const EdgeInsets.fromLTRB(4, 8, 4, 10),
            child: Row(
              spacing: 8,
              children: [
                for (final item in big)
                  Expanded(
                    child: _BigItem(item: item, onTap: () => _choose(item)),
                  ),
              ],
            ),
          ),
        // A menu can hold hundreds of playlists.
        Flexible(
          child: ListView.builder(
            shrinkWrap: true,
            padding: EdgeInsets.zero,
            itemExtentBuilder: (i, _) => i >= rows.length ? null : (identical(rows[i], MenuItem.line) ? 13 : (rows[i].picture == null ? line : thing)),
            itemCount: rows.length,
            itemBuilder: (context, i) => identical(rows[i], MenuItem.line)
                ? Center(
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 10),
                      child: SizedBox(
                        height: 1,
                        width: double.infinity,
                        child: ColoredBox(color: palette.line),
                      ),
                    ),
                  )
                : _RowItem(item: rows[i], onTap: () => _choose(rows[i])),
          ),
        ),
      ],
    );
  }
}

class _BigItem extends StatelessWidget {
  const _BigItem({required this.item, required this.onTap});
  final MenuItem item;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Press(
      onTap: onTap,
      label: item.text,
      toggled: item.on ? true : null,
      shrink: Effects.buttonPressScale,
      radius: BorderRadius.circular(sizes.menuBigRadius),
      child: DecoratedBox(
        decoration: BoxDecoration(color: palette.fill, borderRadius: BorderRadius.circular(sizes.menuBigRadius)),
        child: ConstrainedBox(
          constraints: BoxConstraints(minHeight: sizes.menuBig),
          child: Column(
            mainAxisAlignment: MainAxisAlignment.center,
            spacing: 5,
            children: [
              Glyph(item.icon!, size: sizes.menuBigIcon, color: item.on ? context.accent.line : palette.text),
              Words.line(item.text, types.menuBig, color: palette.text),
            ],
          ),
        ),
      ),
    );
  }
}

class _RowItem extends StatelessWidget {
  const _RowItem({required this.item, required this.onTap});
  final MenuItem item;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Press(
      onTap: onTap,
      selected: item.choice ? item.on : null,
      highlight: palette.fill,
      radius: BorderRadius.circular(sizes.menuItemRadius),
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 12),
        child: Row(
          spacing: 16,
          children: [
            if (item.icon case final icon?) Glyph(icon, size: sizes.menuItemIcon, color: item.danger ? palette.danger : palette.text2),
            if (item.picture case final picture?) SizedBox.square(dimension: 36, child: Artwork(picture, radius: 8, ring: false)),
            Expanded(
              child: Column(
                mainAxisAlignment: MainAxisAlignment.center,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Words.line(item.text, types.menuItem, color: item.danger ? palette.danger : palette.text),
                  if (item.detail case final detail?) Words.line(detail, types.menuItemDetail, color: palette.text2),
                ],
              ),
            ),
            if (item.choice && item.on) Glyph(SottoIcons.check, size: sizes.menuItemIcon, color: palette.text),
          ],
        ),
      ),
    );
  }
}

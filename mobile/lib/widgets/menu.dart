import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import 'cover.dart';
import 'glyph.dart';
import 'layers.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';

/// Something in a menu. [big] ones stand beside each other at the top.
@immutable
final class MenuItem {
  const MenuItem(this.icon, this.text, this.onTap, {this.detail, this.on = false, this.danger = false}) : big = false;
  const MenuItem.big(this.icon, this.text, this.onTap, {this.on = false}) : big = true, detail = null, danger = false;
  final IconShape icon;
  final String text;
  final String? detail;

  /// Called after the menu has begun to close.
  final VoidCallback onTap;
  final bool big, on, danger;
}

/// Shows a menu as a sheet: what it is about, the big items, then the others.
Future<void> showMenu(BuildContext context, {required List<MenuItem> items, int cover = 0, String title = '', String subtitle = '', String heading = ''}) {
  HapticFeedback.selectionClick();
  return showSheet(context, (context, close) => _Menu(items: items, cover: cover, title: title, subtitle: subtitle, heading: heading, close: close));
}

class _Menu extends StatelessWidget {
  const _Menu({required this.items, required this.cover, required this.title, required this.subtitle, required this.heading, required this.close});
  final List<MenuItem> items;
  final int cover;
  final String title, subtitle, heading;
  final VoidCallback close;

  void _choose(MenuItem item) {
    close();
    item.onTap();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, big = items.where((i) => i.big), rows = items.where((i) => !i.big).toList();
    final high = scaled(context, sizes.menuItem, texts: 20);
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
                  SizedBox.square(dimension: sizes.menuCover, child: Cover(cover, radius: 7, ring: false)),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Words.line(title, types.label, color: palette.text),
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
            padding: const EdgeInsets.fromLTRB(12, 4, 12, 8),
            child: Semantics(header: true, child: Words(heading, types.menuTitle, color: palette.text)),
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
            itemExtent: high,
            itemCount: rows.length,
            itemBuilder: (context, i) => _RowItem(item: rows[i], onTap: () => _choose(rows[i])),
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
              Glyph(item.icon, size: sizes.menuBigIcon, color: item.on ? context.accent.line : palette.text),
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
      selected: item.on ? true : null,
      highlight: palette.fill,
      radius: BorderRadius.circular(sizes.menuItemRadius),
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 12),
        child: Row(
          spacing: 16,
          children: [
            Glyph(item.icon, size: sizes.menuItemIcon, color: item.danger ? palette.danger : (item.on ? context.accent.line : palette.text2)),
            Expanded(child: Words.line(item.text, types.menuItem, color: item.danger ? palette.danger : palette.text)),
            if (item.detail case final detail?) Words(detail, types.menuItemDetail, color: palette.text2),
          ],
        ),
      ),
    );
  }
}

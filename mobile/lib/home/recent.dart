import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../pages/page_frame.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/item_row.dart';
import '../widgets/name_tile.dart';
import '../widgets/press.dart';
import '../widgets/words.dart';
import 'pins.dart';

void openRow(BuildContext context, Row row, CoverSource from) => Nav.of(context).open(ItemPlace(row), from: from);

void showRowMenu(BuildContext context, Row row) => showItemMenu(context, row, cover: row.cover, title: row.name, subtitle: row.about);

/// What was played last, with its time.
class Recent extends StatelessWidget {
  const Recent(this.rows, {super.key});
  final List<Row> rows;

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, now = DateTime.now();
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        SectionHead(Texts.homeRecent, gap: sizes.homeColumnsGap, below: 12, height: 28),
        for (final row in rows)
          Padding(
            key: ValueKey(row),
            padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin - ItemRow.inset),
            child: ItemRow(
              art: Art.of(sotto, row),
              title: row.name,
              detail: row.about,
              label: [row.spoken, whenOf(row.played, now: now)].where((s) => s.isNotEmpty).join(', '),
              end: Words(whenOf(row.played, now: now), types.recentWhen, color: context.palette.text3),
              onTap: (from) => openRow(context, row, from),
              onLongPress: () => showRowMenu(context, row),
            ),
          ),
      ],
    );
  }
}

/// Takes the place of the pins while there are none: what was played last or, on the first day, what is in the library.
class RecentTiles extends StatelessWidget {
  const RecentTiles(this.rows, {required this.firstDay, super.key});
  final List<Row> rows;
  final bool firstDay;

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        SectionHead(firstDay ? Texts.homeFromYourLibrary : Texts.homeRecent, gap: PinGrid.gapAbove, below: 12, height: 28),
        PinGrid(
          children: [
            if (firstDay && rows.isNotEmpty)
              _Shuffle(
                onTap: () => sotto
                  ..play(Item.everything, shuffle: true)
                  ..setPlaying(true),
              ),
            for (final row in rows)
              NameTile(
                key: ValueKey(row),
                art: Art.of(sotto, row),
                name: row.name,
                label: row.spoken,
                onTap: (from) => openRow(context, row, from),
                onLongPress: () => showRowMenu(context, row),
              ),
            if (!firstDay) const AddTile(),
          ],
        ),
      ],
    );
  }
}

class _Shuffle extends StatelessWidget {
  const _Shuffle({required this.onTap});
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final accent = context.accent, radius = BorderRadius.circular(sizes.pinRadius);
    return Press(
      onTap: onTap,
      label: Texts.homeShuffleAll,
      shrink: Effects.tilePressScale,
      radius: radius,
      child: Panel(
        color: accent.fill,
        radius: radius,
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          spacing: 7,
          children: [
            Glyph(SottoIcons.shuffle, size: 25, color: accent.onFill),
            Words(Texts.homeShuffleAll, types.shuffleTile, color: accent.onFill, lines: 2, align: TextAlign.center, largest: 1.5),
          ],
        ),
      ),
    );
  }
}

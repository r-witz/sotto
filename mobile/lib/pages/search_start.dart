import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../shared/tokens.dart' show Columns;
import '../widgets/artwork.dart';
import '../widgets/buttons.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/item_row.dart';
import '../widgets/name_tile.dart';
import '../widgets/toast.dart';
import 'page_frame.dart';

/// What the search page shows before anything is typed: what was found and opened before, the genres and the decades.
class SearchStart extends StatefulWidget {
  const SearchStart({required this.onTile, super.key});
  final ValueChanged<Tile> onTile;

  @override
  State<SearchStart> createState() => _SearchStartState();
}

class _SearchStartState extends State<SearchStart> {
  late final Sotto _sotto = Music.of(context).sotto;

  void _forget(Item item) {
    final change = _sotto.forgetSearch(item), toasts = Toasts.of(context);
    item == Item.nothing ? toasts.show(Texts.messageRecentCleared, undo: change) : toasts.remember(change);
    setState(() {});
  }

  @override
  Widget build(BuildContext context) => Ask(
    // An undo brings recent searches back, which the library reports as a change of the home page.
    when: const {EventType.library, EventType.home, EventType.playlists},
    read: (sotto) => (recent: sotto.recentSearches, genres: sotto.genres(), decades: sotto.decades()),
    builder: (context, all) => SliverMainAxisGroup(
      slivers: [
        if (all.recent.isNotEmpty) ...[
          SliverToBoxAdapter(
            child: SectionHead(
              Texts.searchRecent,
              gap: sizes.sectionGapTight,
              end: TextPress(Texts.searchClearRecent, label: Texts.searchClearRecent, onTap: () => _forget(Item.nothing)),
            ),
          ),
          SliverFixedExtentList.builder(
            itemExtent: ItemRow.height(context),
            itemCount: all.recent.length,
            itemBuilder: (context, i) => _Recent(all.recent[i], onForget: () => _forget(all.recent[i])),
          ),
        ],
        if (all.genres.isNotEmpty) ...[
          SliverToBoxAdapter(child: SectionHead(Texts.searchYourGenres, gap: sizes.sectionGapTight)),
          _Tiles(all.genres, columns: Columns.genres(MediaQuery.sizeOf(context).width, phone: true), wide: true, onTile: widget.onTile),
        ],
        if (all.decades.isNotEmpty) ...[
          SliverToBoxAdapter(child: SectionHead(Texts.searchDecades, gap: sizes.sectionGapTight)),
          _Tiles(all.decades, columns: Columns.decades(MediaQuery.sizeOf(context).width, phone: true), wide: false, onTile: widget.onTile),
        ],
        if (all.recent.isEmpty && all.genres.isEmpty && all.decades.isEmpty)
          const SliverToBoxAdapter(
            child: Empty(title: Texts.scanEmptyLibrary, detail: Texts.scanEmptyLibraryDetail),
          ),
      ],
    ),
  );
}

class _Recent extends StatelessWidget {
  const _Recent(this.row, {required this.onForget});
  final Row row;
  final VoidCallback onForget;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin - ItemRow.inset),
      child: ItemRow(
        art: Art.of(Music.of(context).sotto, row),
        title: row.name,
        detail: row.about,
        label: row.spoken,
        onTap: (cover) => Nav.of(context).open(ItemPlace(Item(row.kind, row.id)), from: cover),
        onLongPress: () => showItemMenu(context, row),
        end: IconPress(SottoIcons.close, label: Texts.searchRemoveRecent(row.name), iconSize: 18, color: context.palette.text3, onTap: onForget),
      ),
    );
  }
}

class _Tiles extends StatelessWidget {
  const _Tiles(this.tiles, {required this.columns, required this.wide, required this.onTile});
  final List<Tile> tiles;
  final int columns;
  final bool wide;
  final ValueChanged<Tile> onTile;

  @override
  Widget build(BuildContext context) => SliverPadding(
    padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
    sliver: SliverGrid.builder(
      gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
        crossAxisCount: columns,
        crossAxisSpacing: wide ? sizes.tileWideGap : sizes.decadeGap,
        mainAxisSpacing: wide ? sizes.tileWideGap : sizes.decadeGap,
        childAspectRatio: wide ? sizes.wideTileRatio : 1,
      ),
      itemCount: tiles.length,
      itemBuilder: (context, i) {
        final tile = tiles[i], count = Texts.countAlbums(tile.albums), label = '${tile.title}, $count';
        return wide
            ? NameTile.wide(art: Art(tile.cover), name: tile.title, detail: count, label: label, onTap: (_) => onTile(tile))
            : NameTile(art: Art(tile.cover), name: tile.title, detail: count, type: types.decadeTitle, label: label, onTap: (_) => onTile(tile));
      },
    ),
  );
}

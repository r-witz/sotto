import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../app/back_step.dart';
import '../design/palette.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/empty.dart';
import '../widgets/grids.dart';
import '../widgets/search_field.dart';
import 'page_frame.dart';
import 'search_results.dart';
import 'search_start.dart';

/// Finds albums, tracks, artists, playlists and lyrics while the user types. Until then it offers what was found before, and genres and decades.
class SearchPage extends StatefulWidget {
  const SearchPage({super.key});

  @override
  State<SearchPage> createState() => _SearchPageState();
}

class _SearchPageState extends State<SearchPage> {
  final _text = TextEditingController();

  /// The genre or decade that was chosen. Its name then stands in the field.
  Tile? _tile;
  Kind _kind = Kind.everything;

  @override
  void dispose() {
    _text.dispose();
    super.dispose();
  }

  void _typed(String text) => setState(() => _tile = null);

  void _choose(Tile tile) => setState(() {
    _tile = tile;
    _text.text = tile.title;
  });

  void _leave() => setState(() {
    _tile = null;
    _text.clear();
    _kind = Kind.everything;
  });

  @override
  Widget build(BuildContext context) {
    final find = _text.text.trim(), tile = _tile;
    return BackStep(
      open: find.isNotEmpty,
      onBack: _leave,
      child: PageFrame(
        title: Texts.searchTitle,
        order: find.isEmpty ? null : (find, tile, _kind),
        slivers: [
          SliverToBoxAdapter(child: PageHead.text(context, Texts.searchTitle, height: 38)),
          SliverToBoxAdapter(
            child: Padding(
              padding: EdgeInsets.fromLTRB(sizes.pageMargin, 16, sizes.pageMargin, 0),
              child: SearchField(hint: Texts.searchPlaceholder, text: _text, onChanged: _typed),
            ),
          ),
          if (find.isEmpty)
            SearchStart(onTile: _choose)
          else if (tile != null)
            _TileAlbums(tile)
          else
            SearchResults(find: find, kind: _kind, onKind: (kind) => setState(() => _kind = kind)),
        ],
      ),
    );
  }
}

/// The albums of a genre or a decade.
class _TileAlbums extends StatelessWidget {
  const _TileAlbums(this.tile);
  final Tile tile;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library},
    read: (sotto) => sotto.albums(of: tile),
    builder: (context, albums) => SliverMainAxisGroup(
      slivers: [
        SliverToBoxAdapter(child: SectionHead(tile.title, gap: sizes.sectionGapTight)),
        if (albums.isEmpty) const SliverToBoxAdapter(child: Empty(title: Texts.libraryNoAlbums)) else AlbumGrid(albums),
      ],
    ),
  );
}

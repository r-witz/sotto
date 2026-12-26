import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType;

import '../design/palette.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/album_grid.dart';
import '../widgets/empty.dart';
import '../widgets/search_field.dart';
import '../widgets/track_list.dart';
import 'page_frame.dart';

/// Finds albums and tracks while the user types.
class SearchPage extends StatefulWidget {
  const SearchPage({super.key});

  @override
  State<SearchPage> createState() => _SearchPageState();
}

class _SearchPageState extends State<SearchPage> {
  String _find = '';

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes},
    read: (sotto) => _find.isEmpty ? null : (sotto.albums(find: _find), sotto.tracks(find: _find)),
    builder: (context, found) => PageFrame(
      title: Texts.searchTitle,
      slivers: [
        SliverToBoxAdapter(child: PageHead.text(context, Texts.searchTitle)),
        SliverToBoxAdapter(
          child: Padding(
            padding: EdgeInsets.fromLTRB(sizes.pageMargin, 16, sizes.pageMargin, 0),
            child: SearchField(hint: Texts.searchPlaceholder, onChanged: (text) => setState(() => _find = text.trim())),
          ),
        ),
        if (found case (final albums, final tracks)) ...[
          if (albums.isEmpty && tracks.isEmpty)
            SliverToBoxAdapter(
              child: Empty(title: Texts.searchNoResults(_find), detail: Texts.searchNoResultsDetail),
            ),
          if (albums.isNotEmpty) ...[
            const SliverToBoxAdapter(child: SectionHead(Texts.searchAlbums)),
            AlbumGrid(tracks.isEmpty ? albums : albums.take(4).toList()),
          ],
          if (tracks.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.searchTracks)), TrackList(tracks)],
        ],
      ],
    ),
  );
}

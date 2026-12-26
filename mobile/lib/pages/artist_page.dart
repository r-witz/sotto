import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Item, Kind;

import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/album_grid.dart';
import '../widgets/empty.dart';
import '../widgets/track_list.dart';
import 'page_frame.dart';

/// An artist: what is played most, and the albums.
class ArtistPage extends StatelessWidget {
  const ArtistPage(this.id, {super.key});
  final int id;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes},
    read: (sotto) => (sotto.artist(id), sotto.mostPlayed(id, 5), sotto.albums(of: Item(Kind.artist, id))),
    builder: (context, all) {
      final (artist, most, albums) = all;
      return PageFrame(
        title: artist?.name ?? '',
        titleLeaves: 60,
        slivers: [
          const SliverToBoxAdapter(child: SizedBox(height: PageFrame.bar)),
          if (artist == null)
            const SliverToBoxAdapter(child: Empty(title: Texts.artistGone))
          else ...[
            SliverToBoxAdapter(child: PageHead.text(context, artist.name)),
            if (most.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.artistMostPlayed)), TrackList(most)],
            if (albums.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.artistAlbums)), AlbumGrid(albums)],
          ],
        ],
      );
    },
  );
}

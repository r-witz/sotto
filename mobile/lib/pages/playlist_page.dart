import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Item, Kind;

import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/empty.dart';
import '../widgets/track_list.dart';
import 'page_frame.dart';

/// A playlist, or the liked tracks.
class PlaylistPage extends StatelessWidget {
  const PlaylistPage(this.id, {super.key});
  final int id;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes, EventType.playlists},
    read: (sotto) => (sotto.playlist(id), sotto.tracks(of: Item(Kind.playlist, id))),
    builder: (context, all) {
      final (playlist, tracks) = all;
      final liked = id == Item.liked.id;
      return PageFrame(
        title: playlist?.name ?? '',
        titleLeaves: 60,
        slivers: [
          const SliverToBoxAdapter(child: SizedBox(height: PageFrame.bar)),
          if (playlist == null)
            const SliverToBoxAdapter(child: Empty(title: Texts.playlistGone))
          else ...[
            SliverToBoxAdapter(child: PageHead.text(context, playlist.name)),
            const SliverToBoxAdapter(child: SizedBox(height: 16)),
            if (tracks.isEmpty)
              SliverToBoxAdapter(
                child: Empty(
                  title: liked ? Texts.playlistLikedEmpty : Texts.playlistEmpty,
                  detail: liked ? Texts.playlistLikedEmptyDetail : Texts.playlistEmptyDetail,
                ),
              )
            else
              TrackList(tracks, of: playlist),
          ],
        ],
      );
    },
  );
}

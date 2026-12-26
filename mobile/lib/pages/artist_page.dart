import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Artist, EventType, Filter, Item, Kind;

import '../design/palette.dart';
import '../menus/item_menu.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/buttons.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/grids.dart';
import '../widgets/track_list.dart';
import 'item_head.dart';
import 'page_frame.dart';

/// An artist: what is played most, the albums, tracks that belong to no album, and artists that are alike.
class ArtistPage extends StatelessWidget {
  const ArtistPage(this.id, {super.key});
  final int id;

  static const _most = 5, _similar = 4;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes},
    read: (sotto) {
      final item = Item(Kind.artist, id);
      return (
        artist: sotto.artist(id),
        most: sotto.mostPlayed(id, _most),
        albums: sotto.albums(of: item),
        alone: sotto.tracks(of: item, filter: Filter.alone),
        similar: sotto.similarArtists(id, _similar),
      );
    },
    builder: (context, all) {
      final artist = all.artist;
      if (artist == null) {
        return const PageFrame(
          title: '',
          slivers: [
            SliverToBoxAdapter(child: SizedBox(height: PageFrame.bar)),
            SliverToBoxAdapter(child: Empty(title: Texts.artistGone)),
          ],
        );
      }
      return PageFrame(
        title: artist.name,
        titleLeaves: 250,
        actions: [RoundButton(SottoIcons.more, label: Texts.playerMoreFor(artist.name), onTap: () => showItemMenu(context, artist))],
        slivers: [
          SliverToBoxAdapter(child: _Head(artist)),
          if (all.most.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.artistMostPlayed, gap: 12)), TrackList(all.most)],
          if (all.albums.isNotEmpty) ...[
            const SliverToBoxAdapter(child: SectionHead(Texts.artistAlbums)),
            // Whose they are is known here.
            AlbumGrid(all.albums, detail: (album) => album.year > 0 ? '${album.year}' : ''),
          ],
          if (all.alone.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.unknownWithoutAlbum)), TrackList(all.alone)],
          if (all.similar.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.artistSimilar)), ArtistGrid(all.similar, large: true)],
        ],
      );
    },
  );
}

class _Head extends StatelessWidget {
  const _Head(this.artist);
  final Artist artist;

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto;
    return ItemHead(
      picture: Art.artist(artist.cover),
      title: HeadTitle(artist.name),
      facts: [
        artist.genres,
        [if (artist.albums > 0) Texts.countAlbums(artist.albums), Texts.countTracks(artist.tracks)].join(', '),
      ],
      actions: HeadActions([
        MainButton(icon: SottoIcons.play, text: Texts.albumPlay, onTap: () => sotto.play(artist)),
        RoundButton(SottoIcons.shuffle, label: Texts.albumShuffle, size: sizes.roundButton, onTap: () => sotto.play(artist, start: null, shuffle: true)),
      ]),
    );
  }
}

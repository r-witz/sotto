import 'dart:math' as math;

import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/page_route.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../menus/track_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/album_grid.dart';
import '../widgets/artwork.dart';
import '../widgets/buttons.dart';
import '../widgets/cover_hero.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import '../widgets/track_row.dart';
import 'page_frame.dart';
import '../widgets/words.dart';

/// An album: its cover, what it is, and its tracks.
class AlbumPage extends StatelessWidget {
  const AlbumPage(this.id, {super.key});
  final int id;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes},
    read: (sotto) => (sotto.album(id), sotto.tracks(of: Item(Kind.album, id)), sotto.similarAlbums(id, 4)),
    builder: (context, all) {
      final (album, tracks, similar) = all;
      if (album == null) {
        return PageFrame(
          title: '',
          slivers: const [SliverToBoxAdapter(child: Empty(title: Texts.albumGone))],
        );
      }
      void menu() => showItemMenu(context, album, cover: album.cover, title: album.title, subtitle: album.by);
      return PageFrame(
        title: album.title,
        titleLeaves: 250,
        actions: [RoundButton(SottoIcons.more, label: Texts.albumMore, onTap: menu)],
        slivers: [
          SliverToBoxAdapter(child: _Head(album: album)),
          _Tracks(album: album, tracks: tracks),
          if (album.label.isNotEmpty) SliverToBoxAdapter(child: _Label(album: album)),
          if (similar.isNotEmpty) ...[const SliverToBoxAdapter(child: SectionHead(Texts.albumSimilar)), AlbumGrid(similar)],
        ],
      );
    },
  );
}

class _Head extends StatelessWidget {
  const _Head({required this.album});
  final Album album;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, sotto = Music.of(context).sotto, quality = qualityOf(album.format);
    return Padding(
      padding: EdgeInsets.fromLTRB(sizes.pageMargin, 50 + sizes.heroTop, sizes.pageMargin, 14),
      child: Column(
        children: [
          SizedBox.square(
            dimension: math.min(MediaQuery.sizeOf(context).width * sizes.albumCoverShare, sizes.albumCoverMost),
            child: CoverHero(
              tag: PlaceRoute.of(context)?.cover ?? this,
              picture: Art(album.cover),
              radius: sizes.albumCoverRadius,
              shadows: palette.shadowCoverAlbum,
            ),
          ),
          SizedBox(height: sizes.heroGap),
          Semantics(
            header: true,
            headingLevel: 1,
            child: Words(album.title, types.albumTitle, color: palette.text, align: TextAlign.center),
          ),
          Press(
            onTap: album.artist == 0 ? null : () => Nav.of(context).open(ItemPlace(Item(Kind.artist, album.artist))),
            shrink: Effects.buttonPressScale,
            child: Padding(
              padding: const EdgeInsets.fromLTRB(12, 8, 12, 7),
              child: Words(album.by, types.albumArtist, color: palette.text, align: TextAlign.center),
            ),
          ),
          Words(album.facts, types.body, color: palette.text2, align: TextAlign.center),
          if (quality.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 5),
              child: Words(quality, types.body, color: palette.text2, align: TextAlign.center),
            ),
          const SizedBox(height: 20),
          w.Row(
            mainAxisAlignment: MainAxisAlignment.center,
            spacing: sizes.actionsGap,
            children: [
              MainButton(icon: SottoIcons.play, text: Texts.albumPlay, onTap: () => sotto.play(album)),
              RoundButton(SottoIcons.shuffle, label: Texts.albumShuffle, size: sizes.roundButton, onTap: () => sotto.play(album, start: null, shuffle: true)),
            ],
          ),
        ],
      ),
    );
  }
}

class _Tracks extends StatelessWidget {
  const _Tracks({required this.album, required this.tracks});
  final Album album;
  final Rows<Track> tracks;

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, high = AlbumTrackRow.height(context);
    // Where each disc begins, when there is more than one.
    final starts = <int>[];
    if (album.discs > 1) {
      for (var i = 0; i < tracks.length; i++) {
        if (i == 0 || tracks[i].disc != tracks[i - 1].disc) starts.add(i);
      }
    } else {
      starts.add(0);
    }
    return SliverMainAxisGroup(
      slivers: [
        for (final (n, start) in starts.indexed) ...[
          if (album.discs > 1)
            SliverToBoxAdapter(
              child: Container(
                height: scaled(context, n == 0 ? 30 : 46, texts: 18),
                alignment: Alignment.bottomLeft,
                padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
                child: Semantics(
                  header: true,
                  headingLevel: 3,
                  child: Words(Texts.albumDisc(tracks[start].disc), types.menuHeading, color: context.palette.text2),
                ),
              ),
            ),
          SliverFixedExtentList.builder(
            itemExtent: high,
            itemCount: (n + 1 < starts.length ? starts[n + 1] : tracks.length) - start,
            itemBuilder: (context, at) {
              final i = start + at, track = tracks[i];
              return AlbumTrackRow(
                key: ValueKey(track.id),
                track: track,
                number: track.number,
                artist: track.artistName == album.artistName ? null : track.artistName,
                onTap: () {
                  final player = sotto.player;
                  player.track == track.id ? sotto.setPlaying(!player.playing) : sotto.play(album, start: i);
                },
                onMenu: () => showTrackMenu(context, track),
              );
            },
          ),
        ],
      ],
    );
  }
}

/// The label that published it. The year stands above already.
class _Label extends StatelessWidget {
  const _Label({required this.album});
  final Album album;
  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.fromLTRB(sizes.pageMargin, 20, sizes.pageMargin, 0),
    child: Words(album.label, types.note, color: context.palette.text2),
  );
}

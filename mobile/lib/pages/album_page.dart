import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../menus/track_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/grids.dart';
import '../widgets/artwork.dart';
import '../widgets/buttons.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import '../widgets/track_list.dart';
import '../widgets/one_stop.dart';
import '../widgets/track_row.dart';
import '../widgets/words.dart';
import 'item_head.dart';
import 'page_frame.dart';
import '../widgets/heading.dart';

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
      void menu() => showItemMenu(context, album);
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
    final sotto = Music.of(context).sotto, by = Words(album.by, types.albumArtist, color: context.palette.text, align: TextAlign.center);
    return ItemHead(
      picture: Art(album.cover),
      title: HeadTitle(album.title),
      // "Various artists" lead nowhere.
      link: album.artist == 0
          ? Padding(padding: _linkPadding, child: by)
          : Press(
              onTap: () => Nav.of(context).open(ItemPlace(Item(Kind.artist, album.artist))),
              shrink: Effects.buttonPressScale,
              child: Padding(padding: _linkPadding, child: by),
            ),
      facts: [album.facts, qualityOf(album.format)],
      actions: HeadActions([
        MainButton(icon: SottoIcons.play, text: Texts.albumPlay, onTap: () => sotto.play(album)),
        RoundButton(SottoIcons.shuffle, label: Texts.albumShuffle, size: sizes.roundButton, onTap: () => sotto.play(album, start: null, shuffle: true)),
      ]),
    );
  }

  static const _linkPadding = EdgeInsets.fromLTRB(12, 8, 12, 7);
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
    return OneStop(
      rows: true,
      child: SliverMainAxisGroup(
        slivers: [
          for (final (n, start) in starts.indexed) ...[
            if (album.discs > 1)
              SliverToBoxAdapter(
                child: Container(
                  height: scaled(context, n == 0 ? 30 : 46, texts: 18),
                  alignment: Alignment.bottomLeft,
                  padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
                  child: Heading(3, child: Words(Texts.albumDisc(tracks[start].disc), types.menuHeading, color: context.palette.text2)),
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
                  artist: track.artistName == album.artistName ? null : track.by,
                  onTap: () => playOrPause(context, track, () => sotto.play(album, start: i)),
                  onMenu: () => showTrackMenu(context, track),
                );
              },
            ),
          ],
        ],
      ),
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

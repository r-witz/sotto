import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../menus/track_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../shared/tokens.dart' show TypeStyle;
import '../widgets/artwork.dart';
import '../widgets/chips.dart';
import '../widgets/cover_hero.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/grids.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import '../widgets/track_list.dart';
import '../widgets/words.dart';
import 'page_frame.dart';

/// What a search found, as slivers. [kind] is the only kind that is shown, or [Kind.everything] for a few of each and the best match. The lyrics have
/// no kind of their own and are [Kind.mixed].
class SearchResults extends StatelessWidget {
  const SearchResults({required this.find, required this.kind, required this.onKind, super.key});
  final String find;
  final Kind kind;
  final ValueChanged<Kind> onKind;

  /// How many of each kind the search returns, and how many of them stand among the others.
  static const _limit = 100, _tracks = 6, _tiles = 4, _rows = 6;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.likes, EventType.playlists, EventType.lyrics},
    read: (sotto) => sotto.search(find, limit: _limit),
    builder: (context, found) {
      final sotto = Music.of(context).sotto;
      final kinds = {
        if (found.tracks.isNotEmpty) Kind.track: Texts.searchTracks,
        if (found.albums.isNotEmpty) Kind.album: Texts.searchAlbums,
        if (found.artists.isNotEmpty) Kind.artist: Texts.searchArtists,
        if (found.playlists.isNotEmpty) Kind.playlist: Texts.searchPlaylists,
        if (found.lyrics.isNotEmpty) Kind.mixed: Texts.searchLyrics,
      };
      if (kinds.isEmpty) {
        return SliverToBoxAdapter(
          child: Empty(title: Texts.searchNoResults(find), detail: Texts.searchNoResultsDetail),
        );
      }
      // A kind that was chosen before may have no results now.
      final only = kinds.containsKey(kind) && kinds.length > 1 ? kind : Kind.everything, all = only == Kind.everything;
      bool shows(Kind k) => (all || only == k) && kinds.containsKey(k);
      List<T> part<T>(List<T> list, int most) => all && list.length > most ? list.sublist(0, most) : list;

      final best = all ? found.best : Item.nothing, hasBest = best != Item.nothing;
      final albums = hasBest && best.kind == Kind.album ? found.albums.where((a) => a != best).take(_limit).toList() : found.albums;
      final chips = [Kind.everything, ...kinds.keys];
      void remember(Item item) => sotto.rememberSearch(item);
      Widget head(String title) => SliverToBoxAdapter(child: SectionHead(title, gap: sizes.sectionGapTight));

      return SliverMainAxisGroup(
        slivers: [
          if (kinds.length > 1)
            SliverToBoxAdapter(
              child: Padding(
                padding: const EdgeInsets.only(top: 14),
                child: Chips(names: [Texts.searchAll, ...kinds.values], chosen: chips.indexOf(only), onChoose: (i) => onKind(chips[i])),
              ),
            ),
          if (hasBest) ...[
            const SliverToBoxAdapter(child: SectionHead(Texts.searchBestMatch, gap: 14, below: 8)),
            SliverToBoxAdapter(child: _Best(best, found: found)),
          ],
          if (shows(Kind.track)) ...[
            if (hasBest) const SliverToBoxAdapter(child: SectionHead(Texts.searchTracks, gap: 18, below: 8)) else head(Texts.searchTracks),
            TrackList(found.tracks, first: all ? _tracks : null, find: find),
          ],
          if (shows(Kind.album) && albums.isNotEmpty) ...[head(Texts.searchAlbums), AlbumGrid(part(albums, _tiles), find: find, onOpen: remember)],
          if (shows(Kind.artist) && !(found.artists.length == 1 && found.artists.first == best)) ...[
            head(Texts.searchArtists),
            _artists(context, part(found.artists, _rows), remember),
          ],
          if (shows(Kind.playlist)) ...[
            head(Texts.searchPlaylists),
            PlaylistGrid(
              part(found.playlists, _tiles),
              find: find,
              tight: all,
              onOpen: remember,
              // Either its name was found or some of its tracks were.
              detail: (i) => found.matches[i] > 0 ? Texts.countMatchingTracks(found.matches[i]) : Texts.countTracks(found.playlists[i].tracks),
            ),
          ],
          if (shows(Kind.mixed)) ...[head(Texts.searchInLyrics), _lyrics(context, found, all ? _rows : found.lyrics.length)],
        ],
      );
    },
  );

  Widget _artists(BuildContext context, List<Artist> artists, ValueChanged<Item> remember) => SliverFixedExtentList.builder(
    itemExtent: scaled(context, sizes.rowArtist, texts: 38),
    itemCount: artists.length,
    itemBuilder: (context, i) {
      final artist = artists[i];
      return _Found(
        picture: Art.artist(artist.cover),
        side: sizes.rowArtistCover,
        title: artist.name,
        titleType: types.sourceRow,
        detail: Texts.countAlbums(artist.albums),
        detailType: types.recentDetail,
        label: Texts.spokenArtist(artist.name),
        find: find,
        onMenu: () => showItemMenu(context, artist),
        onTap: (cover) {
          remember(artist);
          Nav.of(context).open(ItemPlace(artist), from: cover);
        },
      );
    },
  );

  Widget _lyrics(BuildContext context, Results found, int most) => SliverFixedExtentList.builder(
    itemExtent: scaled(context, sizes.rowRecent, texts: 40),
    itemCount: most < found.lyrics.length ? most : found.lyrics.length,
    itemBuilder: (context, i) {
      final track = found.lyrics[i], line = found.lines[i], time = line.time;
      return _Found(
        picture: Art(track.cover),
        side: sizes.rowRecentCover,
        title: line.text,
        titleType: types.lyricMatch,
        detail: Texts.playerTitleAndArtist(track.title, track.by),
        detailType: types.queueHead,
        end: time == null ? null : timeOf(time),
        label: '${line.text}, ${Texts.playerTitleAndArtist(track.title, track.by)}',
        find: find,
        onMenu: () => showTrackMenu(context, track),
        // It starts where the words are sung.
        onTap: (_) {
          final sotto = Music.of(context).sotto..playTracks(found.lyrics, start: i);
          if (time != null) sotto.seek(time);
        },
      );
    },
  );
}

/// The one result that is most likely meant, with a button that plays it.
class _Best extends StatefulWidget {
  const _Best(this.item, {required this.found});
  final Item item;
  final Results found;

  @override
  State<_Best> createState() => _BestState();
}

class _BestState extends State<_Best> implements CoverSource {
  late Object _tag = this;

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, palette = context.palette, item = widget.item, row = sotto.row(item);
    if (row == null) return const SizedBox();
    final by = item.kind == Kind.track && row.subtitle.isEmpty ? Texts.unknownArtist : row.about, name = row.name;
    final picture = Art.of(sotto, row), track = item.kind == Kind.track ? sotto.track(item.id) : null;
    final detail = switch (item.kind) {
      Kind.album => Texts.searchAlbumBy(by),
      Kind.track => Texts.searchTrackBy(by),
      Kind.artist => Texts.kindArtist,
      _ => Texts.kindPlaylist,
    };
    void play() {
      if (item.kind != Kind.track) sotto.rememberSearch(item);
      sotto.play(item);
    }

    void open() {
      if (track != null) return playOrPause(context, track, play);
      sotto.rememberSearch(item);
      Nav.of(context).open(ItemPlace(item), from: this);
    }

    return Padding(
      padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
      child: Panel(
        color: palette.card,
        radius: BorderRadius.circular(sizes.cardRadius),
        shadows: palette.shadowCard,
        child: w.Row(
          children: [
            Expanded(
              child: Press(
                onTap: open,
                onLongPress: () => track != null ? showTrackMenu(context, track) : showItemMenu(context, item),
                label: '$name, $detail',
                shrink: Effects.tilePressScale,
                radius: BorderRadius.circular(sizes.cardRadius),
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(10, 10, 0, 10),
                  child: w.Row(
                    spacing: 14,
                    children: [
                      SizedBox.square(
                        dimension: sizes.bestCover,
                        child: CoverHero(tag: _tag, picture: picture, radius: picture.round ? 9999 : sizes.bestCoverRadius, shadows: const []),
                      ),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Words.line(name, types.bestTitle, color: palette.text),
                            Words.line(detail, types.body, color: palette.text2),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ),
            const SizedBox(width: 12),
            Press(
              onTap: play,
              label: Texts.playerPlayThing(name),
              shrink: Effects.playPressScale,
              radius: Panel.round,
              child: Panel(
                color: context.accent.fill,
                radius: Panel.round,
                child: SizedBox.square(
                  dimension: sizes.bestPlay,
                  child: Center(child: Glyph(SottoIcons.play, size: 24, color: context.accent.onFill)),
                ),
              ),
            ),
            const SizedBox(width: 14),
          ],
        ),
      ),
    );
  }
}

/// A row for an artist or a line of lyrics.
class _Found extends StatefulWidget {
  const _Found({
    required this.picture,
    required this.side,
    required this.title,
    required this.titleType,
    required this.detail,
    required this.detailType,
    required this.label,
    required this.find,
    required this.onTap,
    required this.onMenu,
    this.end,
  });
  final Art picture;

  /// The size of the cover.
  final double side;
  final String title, detail, label, find;
  final TypeStyle titleType, detailType;

  /// At the right.
  final String? end;
  final ValueChanged<CoverSource> onTap;
  final VoidCallback onMenu;

  @override
  State<_Found> createState() => _FoundState();
}

class _FoundState extends State<_Found> implements CoverSource {
  late Object _tag = this;

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Padding(
      padding: EdgeInsets.symmetric(horizontal: sizes.rowsMargin),
      child: Press(
        onTap: () => widget.onTap(this),
        onLongPress: widget.onMenu,
        label: widget.label,
        highlight: palette.fill,
        radius: BorderRadius.circular(sizes.rowRecentRadius),
        child: Padding(
          padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin - sizes.rowsMargin),
          child: w.Row(
            spacing: 14,
            children: [
              SizedBox.square(
                dimension: widget.side,
                child: CoverHero(tag: _tag, picture: widget.picture, radius: widget.picture.round ? 9999 : sizes.rowRecentCoverRadius, shadows: const []),
              ),
              Expanded(
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Words.line(widget.title, widget.titleType, color: palette.text, find: widget.find),
                    Words.line(widget.detail, widget.detailType, color: palette.text2),
                  ],
                ),
              ),
              if (widget.end case final end?) Words(end, types.trackTime, color: palette.text2),
            ],
          ),
        ),
      ),
    );
  }
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, Artist, Item, Playlist;

import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import 'artwork.dart';
import 'bars.dart';
import 'cover_hero.dart';
import 'plates.dart';
import 'press.dart';
import 'scale.dart';
import 'when.dart';
import 'words.dart';

/// A cover with its title and artist, as it stands in a grid. Pressing it opens its page, into which the cover grows.
class AlbumTile extends StatelessWidget {
  const AlbumTile({required this.album, this.detail, this.find = '', this.onOpen, super.key});
  final Album album;

  /// What stands below the title instead of the artist.
  final String? detail;

  /// See [Words.find].
  final String find;

  /// Called before its page opens.
  final VoidCallback? onOpen;

  /// The height of a tile that is [width] wide.
  static double height(BuildContext context, double width) => width + sizes.tileTitleGap + scaled(context, 37, texts: 37, title: types.coverTitle.lineHeight);

  @override
  Widget build(BuildContext context) => _Tile(
    item: album,
    picture: Art(album.cover),
    label: '${album.title}, ${album.by}, ${Texts.kindAlbum}',
    title: album.title,
    detail: detail ?? album.by,
    find: find,
    onOpen: onOpen,
    current: (music) => music.track.value?.album == album.id,
  );
}

/// A playlist, as a stack of covers.
class PlaylistTile extends StatelessWidget {
  const PlaylistTile({required this.playlist, this.detail, this.find = '', this.onOpen, super.key});
  final Playlist playlist;

  /// What stands below the title instead of the number of tracks.
  final String? detail;
  final String find;
  final VoidCallback? onOpen;

  static double height(BuildContext context, double width) => AlbumTile.height(context, width);

  @override
  Widget build(BuildContext context) => _Tile(
    item: playlist,
    picture: Art.playlist(playlist),
    plates: playlist.covers,
    label: Texts.spokenPlaylist(playlist.name, Texts.countTracks(playlist.tracks)),
    title: playlist.name,
    detail: detail ?? Texts.countTracks(playlist.tracks),
    find: find,
    onOpen: onOpen,
    current: (music) => music.player.value.from == playlist,
  );
}

/// An artist, with a round cover. [large] is without the number of albums, as below "Similar artists".
class ArtistTile extends StatelessWidget {
  const ArtistTile({required this.artist, this.large = false, this.find = '', this.onOpen, super.key});
  final Artist artist;
  final bool large;
  final String find;
  final VoidCallback? onOpen;

  static double height(BuildContext context, double width, {bool large = false}) =>
      width +
      (large
          ? sizes.tileTitleGap + scaled(context, 19, texts: 19, title: types.coverTitle.lineHeight)
          : sizes.peopleTitleGap + scaled(context, 35, texts: 35, title: types.peopleTitle.lineHeight));

  @override
  Widget build(BuildContext context) => _Tile(
    item: artist,
    picture: Art.artist(artist.cover),
    label: Texts.spokenArtist(artist.name),
    title: artist.name,
    detail: large ? null : Texts.countAlbums(artist.albums),
    small: !large,
    find: find,
    onOpen: onOpen,
    current: (music) => music.track.value?.artist == artist.id,
  );
}

class _Tile extends StatefulWidget {
  const _Tile({
    required this.item,
    required this.picture,
    required this.label,
    required this.title,
    required this.detail,
    required this.find,
    required this.onOpen,
    required this.current,
    this.plates = const [],
    this.small = false,
  });
  final Item item;
  final Art picture;
  final String label, title, find;
  final String? detail;
  final VoidCallback? onOpen;

  /// Whether it is what plays now.
  final bool Function(Music music) current;
  final List<int> plates;

  /// The smaller names of artists that stand three beside each other.
  final bool small;

  @override
  State<_Tile> createState() => _TileState();
}

class _TileState extends State<_Tile> implements CoverSource {
  late Object _tag = this;

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  void _open() {
    widget.onOpen?.call();
    Nav.of(context).open(ItemPlace(widget.item), from: this);
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, round = widget.picture.round, music = Music.of(context);
    final name = widget.small ? types.peopleTitle : types.coverTitle, more = widget.small ? types.peopleDetail : types.coverDetail;
    final align = round ? TextAlign.center : TextAlign.start, radius = round ? 9999.0 : sizes.coverRadius;
    return Press(
      onTap: _open,
      onLongPress: () => showItemMenu(context, widget.item),
      label: widget.label,
      shrink: Effects.tilePressScale,
      radius: BorderRadius.circular(sizes.coverRadius),
      child: When(
        watch: Listenable.merge([music.track, music.player]),
        test: () => widget.current(music),
        builder: (context, current) {
          final title = Words.title(widget.title, name, color: palette.text, align: align, find: widget.find);
          return Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              AspectRatio(
                aspectRatio: 1,
                child: Plates(
                  covers: widget.plates,
                  child: Stack(
                    fit: StackFit.expand,
                    children: [
                      CoverHero(tag: _tag, picture: widget.picture, radius: radius, shadows: palette.shadowCover),
                      if (current && !round) const Positioned(left: 10, bottom: 10, child: _Playing()),
                    ],
                  ),
                ),
              ),
              SizedBox(height: widget.small ? sizes.peopleTitleGap : sizes.tileTitleGap),
              if (current && round)
                Row(
                  mainAxisAlignment: MainAxisAlignment.center,
                  spacing: 9,
                  children: [
                    Flexible(child: title),
                    const SizedBox.square(dimension: 12, child: Bars()),
                  ],
                )
              else
                title,
              if (widget.detail case final detail?) Words.line(detail, more, color: palette.text2, align: align),
            ],
          );
        },
      ),
    );
  }
}

/// The badge on the cover of what plays now.
class _Playing extends StatelessWidget {
  const _Playing();

  @override
  Widget build(BuildContext context) => Panel(
    color: context.palette.badge,
    radius: Panel.round,
    shadows: context.palette.shadowBadge,
    child: SizedBox(
      width: 34,
      height: sizes.badgeHeight,
      child: const Center(child: SizedBox.square(dimension: 12, child: Bars())),
    ),
  );
}

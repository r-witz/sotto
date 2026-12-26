import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, Artist, Playlist;

import '../design/palette.dart';
import '../shared/tokens.dart' show Columns;
import 'one_stop.dart';
import 'tile.dart';

/// How a grid divides the width of the page.
@immutable
final class Division {
  const Division({required this.columns, required this.columnGap, required this.rowGap, required this.height, this.top = 0});
  final int columns;
  final double columnGap, rowGap, height;

  /// Room above the first row.
  final double top;

  /// From one row to the next.
  double get step => height + rowGap;

  static Division _of(int columns, double columnGap, double rowGap, double Function(double width) height, BuildContext context, {double top = 0}) {
    final width = (MediaQuery.sizeOf(context).width - 2 * sizes.pageMargin - (columns - 1) * columnGap) / columns;
    return Division(columns: columns, columnGap: columnGap, rowGap: rowGap, height: height(width), top: top);
  }

  static double _page(BuildContext context) => MediaQuery.sizeOf(context).width;

  static Division albums(BuildContext context) =>
      _of(Columns.covers(_page(context), phone: true), sizes.gridColumnGap, sizes.gridRowGap, (width) => AlbumTile.height(context, width), context);

  /// [tight]: as in a section that has only a few of them.
  static Division playlists(BuildContext context, {bool tight = false}) => _of(
    Columns.covers(_page(context), phone: true),
    sizes.gridColumnGap,
    tight ? sizes.stackRowGapTight : sizes.stackRowGap,
    (width) => PlaylistTile.height(context, width),
    context,
    top: sizes.stackTop,
  );

  static Division artists(BuildContext context, {bool large = false}) => large
      ? _of(
          Columns.covers(_page(context), phone: true),
          sizes.gridColumnGap,
          sizes.gridRowGap,
          (width) => ArtistTile.height(context, width, large: true),
          context,
        )
      : _of(
          // Large text gets one column less, or only the first word of a name could be read.
          Columns.people(_page(context), phone: true) - (MediaQuery.textScalerOf(context).scale(10) >= 15 ? 1 : 0),
          sizes.peopleColumnGap,
          sizes.peopleRowGap,
          (width) => ArtistTile.height(context, width),
          context,
          top: 4,
        );
}

/// A grid for a scroll view. Only what can be seen is built, however long the list is.
class TileGrid extends StatelessWidget {
  const TileGrid({required this.division, required this.count, required this.tile, super.key});
  final Division division;
  final int count;
  final Widget Function(BuildContext context, int index) tile;

  @override
  Widget build(BuildContext context) => OneStop(
    child: SliverPadding(
      padding: EdgeInsets.fromLTRB(sizes.pageMargin, division.top, sizes.pageMargin, 0),
      sliver: SliverGrid.builder(
        gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
          crossAxisCount: division.columns,
          crossAxisSpacing: division.columnGap,
          mainAxisSpacing: division.rowGap,
          mainAxisExtent: division.height,
        ),
        itemCount: count,
        itemBuilder: tile,
      ),
    ),
  );
}

class AlbumGrid extends StatelessWidget {
  const AlbumGrid(this.albums, {this.detail, this.find = '', this.onOpen, super.key});
  final List<Album> albums;

  /// What stands below the title instead of the artist.
  final String Function(Album album)? detail;

  /// What was searched for: it is bold in the titles.
  final String find;
  final ValueChanged<Album>? onOpen;

  @override
  Widget build(BuildContext context) => TileGrid(
    division: Division.albums(context),
    count: albums.length,
    tile: (context, i) {
      final album = albums[i];
      return AlbumTile(key: ValueKey(album.id), album: album, detail: detail?.call(album), find: find, onOpen: () => onOpen?.call(album));
    },
  );
}

class PlaylistGrid extends StatelessWidget {
  const PlaylistGrid(this.playlists, {this.detail, this.find = '', this.tight = false, this.onOpen, super.key});
  final List<Playlist> playlists;

  /// What stands below the name instead of the number of tracks.
  final String Function(int index)? detail;
  final String find;

  /// See [Division.playlists].
  final bool tight;
  final ValueChanged<Playlist>? onOpen;

  @override
  Widget build(BuildContext context) => TileGrid(
    division: Division.playlists(context, tight: tight),
    count: playlists.length,
    tile: (context, i) {
      final playlist = playlists[i];
      return PlaylistTile(key: ValueKey(playlist.id), playlist: playlist, detail: detail?.call(i), find: find, onOpen: () => onOpen?.call(playlist));
    },
  );
}

/// Artists. [large] ones stand two beside each other and have only their name.
class ArtistGrid extends StatelessWidget {
  const ArtistGrid(this.artists, {this.large = false, super.key});
  final List<Artist> artists;
  final bool large;

  @override
  Widget build(BuildContext context) => TileGrid(
    division: Division.artists(context, large: large),
    count: artists.length,
    tile: (context, i) => ArtistTile(key: ValueKey(artists[i].id), artist: artists[i], large: large),
  );
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, Item;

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
import 'press.dart';
import 'scale.dart';
import 'when.dart';
import 'words.dart';

/// A cover with its title and artist, as it stands in a grid. Pressing it opens its page, into which the cover grows.
class AlbumTile extends StatefulWidget {
  const AlbumTile({required this.album, super.key});
  final Album album;

  /// The height of a tile that is [width] wide.
  static double height(BuildContext context, double width) => width + sizes.tileTitleGap + scaled(context, 37, texts: 37);

  @override
  State<AlbumTile> createState() => _AlbumTileState();
}

class _AlbumTileState extends State<AlbumTile> implements CoverSource {
  late Object _tag = this;

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, album = widget.album, radius = sizes.coverRadius;
    return Press(
      onTap: () => Nav.of(context).open(ItemPlace(album), from: this),
      onLongPress: () => showItemMenu(context, album, cover: album.cover, title: album.title, subtitle: album.by),
      label: '${album.title}, ${album.by}, ${Texts.kindAlbum}',
      shrink: Effects.tilePressScale,
      radius: BorderRadius.circular(radius),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          AspectRatio(
            aspectRatio: 1,
            child: Stack(
              fit: StackFit.expand,
              children: [
                CoverHero(tag: _tag, picture: Art(album.cover), radius: radius, shadows: palette.shadowCover),
                Positioned(left: 10, bottom: 10, child: _Playing(album: album)),
              ],
            ),
          ),
          SizedBox(height: sizes.tileTitleGap),
          Words.line(album.title, types.coverTitle, color: palette.text),
          Words.line(album.by, types.coverDetail, color: palette.text2),
        ],
      ),
    );
  }
}

/// The badge on the cover of what plays now.
class _Playing extends StatelessWidget {
  const _Playing({required this.album});
  final Item album;

  @override
  Widget build(BuildContext context) => When(
    watch: Music.of(context).track,
    test: () => Music.of(context).track.value?.album == album.id,
    builder: (context, current) => current
        ? Panel(
            color: context.palette.badge,
            radius: Panel.round,
            shadows: context.palette.shadowBadge,
            child: SizedBox(
              width: 34,
              height: sizes.badgeHeight,
              child: const Center(child: SizedBox.square(dimension: 12, child: Bars())),
            ),
          )
        : const SizedBox(),
  );
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Kind, Track;

import '../app/nav.dart';
import '../app/place.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../player/player_sheet.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import 'shared_items.dart';

/// The menu of a track. The page of its own album does not offer to go there. [onRemove]: takes it out of the playlist whose page this is.
Future<void> showTrackMenu(BuildContext context, Track track, {VoidCallback? onRemove}) {
  final sotto = Music.of(context).sotto, nav = Nav.of(context), player = PlayerSheet.of(context), liked = track.liked, here = nav.place;
  void go(Item to) {
    player.close();
    nav.open(ItemPlace(to));
  }

  final onItsAlbum = here is ItemPlace && here.item == Item(Kind.album, track.album) && !player.isShown;
  return showMenu(
    context,
    picture: Art(track.cover),
    title: track.title,
    subtitle: track.by,
    items: [
      MenuItem.big(liked ? SottoIcons.heartFill : SottoIcons.heart, liked ? Texts.menuLiked : Texts.menuLike, () => sotto.like(track, !liked), on: liked),
      ...sharedItems(context, track, track.title),
      if (track.album != 0 && !onItsAlbum) MenuItem(SottoIcons.album, Texts.menuGoToAlbum, () => go(Item(Kind.album, track.album))),
      if (track.artist != 0) MenuItem(SottoIcons.artist, Texts.menuGoToArtist, () => go(Item(Kind.artist, track.artist))),
      if (onRemove != null) MenuItem(SottoIcons.close, Texts.menuRemoveFromPlaylist, onRemove),
    ],
  );
}

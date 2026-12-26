import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Kind, Playlist, Sotto, SottoException;

import '../app/nav.dart';
import '../app/place.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import '../widgets/toast.dart';

/// What only a playlist offers: to edit and to delete it. The liked tracks can be put away one by one, but the list itself always stays.
List<MenuItem> playlistItems(BuildContext context, Playlist playlist, {VoidCallback? onEdit}) {
  final liked = playlist == Item.liked;
  if (liked ? playlist.tracks == 0 : !playlist.canEdit) return const [];
  final nav = Nav.of(context);
  return [
    MenuItem.line,
    MenuItem(SottoIcons.pencil, Texts.menuEdit, onEdit ?? () => nav.open(ItemPlace(playlist, editing: true))),
    if (!liked) MenuItem(SottoIcons.trash, Texts.menuDelete, () => deletePlaylist(context, playlist)),
  ];
}

/// Deletes a playlist without a question, because it can be taken back.
void deletePlaylist(BuildContext context, Playlist playlist) {
  final nav = Nav.of(context), toast = Toasts.of(context), place = nav.place;
  final change = Music.of(context).sotto.deletePlaylist(playlist.id);
  if (change == 0) return;
  if (place is ItemPlace && place.item == playlist) nav.leave();
  toast.show(Texts.messagePlaylistDeleted(playlist.name), undo: change);
}

/// Makes an empty playlist, and opens it ready to be named.
void createPlaylist(BuildContext context) {
  final nav = Nav.of(context), sotto = Music.of(context).sotto;
  try {
    nav.open(ItemPlace(Item(Kind.playlist, sotto.newPlaylist(freeName(sotto))), editing: true));
  } on SottoException {
    Toasts.of(context).show(Texts.problemSomethingWrong);
  }
}

/// A name for a new playlist that no other has.
String freeName(Sotto sotto) {
  final taken = {for (final p in sotto.playlists()) p.title};
  if (!taken.contains(Texts.playlistNewName)) return Texts.playlistNewName;
  for (var i = 2; ; i++) {
    final name = Texts.playlistNewNameNumbered(i);
    if (!taken.contains(name)) return name;
  }
}

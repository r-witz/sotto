import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, Artist, Item, Kind, Playlist, Sotto;

import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import '../widgets/toast.dart';
import 'playlist_items.dart';
import 'shared_items.dart';

/// The menu of an album, an artist or a playlist. [onEdit]: what Edit does on the page of the playlist itself.
Future<void> showItemMenu(BuildContext context, Item item, {VoidCallback? onEdit}) async {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context), pinned = sotto.pins.contains(item);
  final found = switch (item.kind) {
    Kind.album => sotto.album(item.id),
    Kind.artist => sotto.artist(item.id),
    Kind.playlist => sotto.playlist(item.id),
    _ => throw ArgumentError('${item.kind} has no menu'),
  };
  // It can have gone in this moment.
  if (found == null) return;
  final (picture, title, subtitle) = switch (found) {
    Album() => (Art(found.cover), found.title, found.by),
    Artist() => (Art.artist(found.cover), found.name, Texts.kindArtist),
    Playlist() => (Art.playlist(found), found.name, Texts.kindPlaylist),
    _ => throw StateError('$found'),
  };
  void pin() {
    if (!pinned && sotto.pins.length >= Sotto.mostPins) return toast.show(Texts.pinTooMany);
    final change = sotto.pin(item, !pinned);
    toast.show(pinned ? Texts.messageUnpinned(title) : Texts.messagePinned(title), undo: change);
  }

  await showMenu(
    context,
    picture: picture,
    title: title,
    subtitle: subtitle,
    items: [
      MenuItem.big(SottoIcons.pin, pinned ? Texts.menuPinned : Texts.menuPin, pin, on: pinned),
      ...sharedItems(context, found, title),
      if (found is Playlist) ...playlistItems(context, found, onEdit: onEdit),
    ],
  );
}

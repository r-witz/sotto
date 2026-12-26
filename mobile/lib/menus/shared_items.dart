import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Sotto;

import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import '../widgets/toast.dart';

/// What every menu offers for a track, an album, an artist or a playlist.
List<MenuItem> sharedItems(BuildContext context, Item item, String title) {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context), add = showAddToPlaylist;
  final download = sotto.source.canDownload ? sotto.downloadState(item) : null,
      kept = download != null && download.tracks > 0 && download.done == download.tracks;
  return [
    MenuItem.big(SottoIcons.plus, Texts.menuPlaylist, () => add(context, item)),
    if (download != null)
      MenuItem.big(kept ? SottoIcons.downloaded : SottoIcons.download, kept ? Texts.menuDownloaded : Texts.menuDownload, () {
        final change = sotto.download(item, !kept);
        toast.show(kept ? Texts.messageRemovedFromDevice : Texts.messageDownloading(title), undo: change);
      }, on: kept),
    MenuItem(SottoIcons.next, Texts.menuPlayNext, () => toast.show(Texts.messageWillPlayNext(title), undo: sotto.playNext(item))),
    MenuItem(SottoIcons.queue, Texts.menuAddToQueue, () => toast.show(Texts.messageAddedToQueue(title), undo: sotto.playLast(item))),
  ];
}

/// Lets the user choose a playlist for [item], or begin a new one with it.
Future<void> showAddToPlaylist(BuildContext context, Item item) {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context);
  void addTo(int playlist, String name) => toast.show(Texts.messageAddedToPlaylist(name), undo: sotto.addToPlaylist(playlist, item));
  return showMenu(
    context,
    heading: Texts.playlistAddTo,
    items: [
      MenuItem(SottoIcons.plus, Texts.menuNewPlaylist, () {
        final name = freeName(sotto);
        addTo(sotto.newPlaylist(name), name);
      }),
      for (final p in sotto.playlists())
        if (p.canEdit) MenuItem(SottoIcons.music, p.name, () => addTo(p.id, p.name), detail: Texts.countTracks(p.tracks)),
    ],
  );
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

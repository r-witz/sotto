import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show DownloadState, Item, Playlist;

import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import '../widgets/toast.dart';
import 'playlist_items.dart';

/// What every menu offers for a track, an album, an artist or a playlist.
List<MenuItem> sharedItems(BuildContext context, Item item, String title) {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context), add = showAddToPlaylist;
  final download = sotto.source.canDownload ? sotto.downloadState(item) : null,
      kept = download != null && download.tracks > 0 && download.done == download.tracks;
  return [
    MenuItem.big(SottoIcons.plus, Texts.menuPlaylist, () => add(context, item)),
    if (download != null)
      MenuItem.big(kept ? SottoIcons.downloaded : SottoIcons.download, _downloadText(download, kept: kept), () {
        final had = kept || download.running, change = sotto.download(item, !had);
        toast.show(had ? Texts.messageRemovedFromDevice : Texts.messageDownloading(title), undo: change);
      }, on: kept),
    // An empty playlist has nothing to play.
    if (item is! Playlist || item.tracks > 0) ...[
      MenuItem(SottoIcons.next, Texts.menuPlayNext, () => toast.show(Texts.messageWillPlayNext(title), undo: sotto.playNext(item))),
      MenuItem(SottoIcons.queue, Texts.menuAddToQueue, () => toast.show(Texts.messageAddedToQueue(title), undo: sotto.playLast(item))),
    ],
  ];
}

/// What the button says: what it does, or how far it is.
String _downloadText(DownloadState state, {required bool kept}) => kept
    ? Texts.menuDownloaded
    : state.waiting
    ? Texts.downloadWaiting
    : state.running
    ? Texts.downloadProgress(state.done, state.tracks)
    : Texts.menuDownload;

/// Lets the user choose a playlist for [item], or begin a new one with it.
Future<void> showAddToPlaylist(BuildContext context, Item item) {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context);
  void addTo(int playlist, String name) => toast.show(Texts.messageAddedToPlaylist(name), undo: sotto.addToPlaylist(playlist, item));
  final others = [
    for (final p in sotto.playlists())
      if (p.canEdit && p != item) p,
  ];
  return showMenu(
    context,
    heading: Texts.playlistAddTo,
    items: [
      MenuItem(SottoIcons.plus, Texts.menuNewPlaylist, () {
        final name = freeName(sotto);
        addTo(sotto.newPlaylist(name), name);
      }),
      if (others.isNotEmpty) MenuItem.line,
      for (final p in others) MenuItem.thing(Art.playlist(p), p.name, () => addTo(p.id, p.name), detail: Texts.countTracks(p.tracks)),
    ],
  );
}

import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Track;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import 'bars.dart';
import 'buttons.dart';
import 'cover.dart';
import 'glyph.dart';
import 'press.dart';
import 'scale.dart';
import 'when.dart';
import 'words.dart';

/// A track on the page of its album: number, title, length.
class AlbumTrackRow extends StatelessWidget {
  const AlbumTrackRow({required this.track, required this.number, required this.artist, required this.onTap, required this.onMenu, super.key});
  final Track track;

  /// 0 when the tags do not say.
  final int number;

  /// Shown below the title when it is not the artist of the album.
  final String? artist;
  final VoidCallback onTap, onMenu;

  static double height(BuildContext context) => scaled(context, sizes.rowAlbum, texts: 37, title: types.trackTitle.lineHeight);

  @override
  Widget build(BuildContext context) => When(
    watch: Music.of(context).player,
    test: () => Music.of(context).player.value.track == track.id,
    builder: (context, current) {
      final palette = context.palette;
      return _Row(
        label: '${track.title}, ${track.artistName}, ${timeOf(track.length)}${track.liked ? ', ${Texts.playerLiked}' : ''}',
        current: current,
        track: track,
        onTap: onTap,
        onMenu: onMenu,
        children: [
          const SizedBox(width: 12),
          SizedBox(
            width: 22,
            child: Center(child: current ? const Bars() : Words.line(number == 0 ? '' : '$number', types.trackTime, color: palette.text3)),
          ),
          const SizedBox(width: 12),
          Expanded(child: _Titles(track.title, artist, current: current)),
          const SizedBox(width: 12),
          Words(timeOf(track.length), types.trackTime, color: palette.text2),
          const SizedBox(width: 2),
        ],
      );
    },
  );
}

/// A track in any other list: cover, title, artist.
class CoverTrackRow extends StatelessWidget {
  const CoverTrackRow({required this.track, required this.onTap, required this.onMenu, this.find = '', super.key});
  final Track track;
  final VoidCallback onTap, onMenu;

  /// See [Words.find].
  final String find;

  static double height(BuildContext context) => scaled(context, sizes.rowTrack, texts: 37, title: types.trackTitle.lineHeight);

  @override
  Widget build(BuildContext context) => When(
    watch: Music.of(context).player,
    test: () => Music.of(context).player.value.track == track.id,
    builder: (context, current) => _Row(
      label: '${track.title}, ${track.artistName}, ${timeOf(track.length)}${track.liked ? ', ${Texts.playerLiked}' : ''}',
      current: current,
      track: track,
      onTap: onTap,
      onMenu: onMenu,
      children: [
        const SizedBox(width: 12),
        SizedBox.square(
          dimension: sizes.rowCover,
          child: Cover(track.cover, radius: sizes.rowCoverRadius, ring: false),
        ),
        const SizedBox(width: 12),
        Expanded(
          child: _Titles(track.title, track.by, current: current, find: find),
        ),
        const SizedBox(width: 4),
      ],
    ),
  );
}

/// A track in a playlist that is being edited: it is not played but moved and removed. For a screen reader the row is one thing that offers both.
class EditTrackRow extends StatelessWidget {
  const EditTrackRow({required this.track, required this.onRemove, this.handle, this.moves = const {}, super.key});
  final Track track;
  final VoidCallback onRemove;

  /// null: the order cannot be changed.
  final Widget? handle;
  final Map<CustomSemanticsAction, VoidCallback> moves;

  @override
  Widget build(BuildContext context) => Semantics(
    container: true,
    label: '${track.title}, ${track.by}',
    customSemanticsActions: {
      CustomSemanticsAction(label: Texts.playlistRemoveTrack(track.title)): onRemove,
      ...moves,
    },
    child: ExcludeSemantics(
      child: Padding(
        padding: const EdgeInsets.only(left: 24, right: 12),
        child: Row(
          children: [
            Expanded(
              child: Opacity(
                opacity: track.gone ? Effects.offOpacity : 1,
                child: Row(
                  spacing: 12,
                  children: [
                    SizedBox.square(
                      dimension: sizes.rowCover,
                      child: Cover(track.cover, radius: sizes.rowCoverRadius, ring: false),
                    ),
                    Expanded(child: _Titles(track.title, track.by, current: false)),
                  ],
                ),
              ),
            ),
            IconPress(SottoIcons.close, label: Texts.playlistRemoveTrack(track.title), iconSize: 20, onTap: onRemove),
            ?handle,
          ],
        ),
      ),
    ),
  );
}

class _Titles extends StatelessWidget {
  const _Titles(this.title, this.artist, {required this.current, this.find = ''});
  final String title, find;
  final String? artist;
  final bool current;

  @override
  Widget build(BuildContext context) {
    final name = Words.title(title, types.trackTitle, color: current ? context.accent.text : context.palette.text, find: find);
    if (artist == null) return name;
    return Column(
      mainAxisAlignment: MainAxisAlignment.center,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        name,
        Words.line(artist!, types.trackDetail, color: context.palette.text2, find: find),
      ],
    );
  }
}

class _Row extends StatelessWidget {
  const _Row({required this.label, required this.track, required this.current, required this.onTap, required this.onMenu, required this.children});
  final String label;
  final Track track;
  final bool current;
  final VoidCallback onTap, onMenu;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.symmetric(horizontal: 12),
    child: Row(
      children: [
        Expanded(
          child: Press(
            onTap: onTap,
            onLongPress: onMenu,
            label: label,
            selected: current,
            highlight: context.palette.fill,
            radius: const BorderRadius.all(Radius.circular(14)),
            // Pale when it cannot be played: its file is gone, or it is only on a server that is out of reach.
            child: ValueListenableBuilder(
              valueListenable: Music.of(context).away,
              builder: (context, away, row) => Opacity(opacity: track.gone || (away && !track.here) ? Effects.offOpacity : 1, child: row),
              child: Row(children: children),
            ),
          ),
        ),
        IconPress(SottoIcons.more, label: Texts.playerMoreFor(track.title), iconSize: 20, onTap: onMenu),
      ],
    ),
  );
}

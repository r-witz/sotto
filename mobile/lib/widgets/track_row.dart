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

  static double height(BuildContext context) => scaled(context, sizes.rowAlbum, texts: 37);

  @override
  Widget build(BuildContext context) => When(
    watch: Music.of(context).player,
    test: () => Music.of(context).player.value.track == track.id,
    builder: (context, current) {
      final palette = context.palette;
      return _Row(
        label: '${track.title}, ${track.artistName}, ${timeOf(track.length)}${track.liked ? ', ${Texts.playerLiked}' : ''}',
        current: current,
        gone: track.gone,
        onTap: onTap,
        onMenu: onMenu,
        title: track.title,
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
  const CoverTrackRow({required this.track, required this.onTap, required this.onMenu, super.key});
  final Track track;
  final VoidCallback onTap, onMenu;

  static double height(BuildContext context) => scaled(context, sizes.rowTrack, texts: 37);

  @override
  Widget build(BuildContext context) => When(
    watch: Music.of(context).player,
    test: () => Music.of(context).player.value.track == track.id,
    builder: (context, current) => _Row(
      label: '${track.title}, ${track.artistName}, ${timeOf(track.length)}${track.liked ? ', ${Texts.playerLiked}' : ''}',
      current: current,
      gone: track.gone,
      onTap: onTap,
      onMenu: onMenu,
      title: track.title,
      children: [
        const SizedBox(width: 12),
        SizedBox.square(
          dimension: sizes.rowCover,
          child: Cover(track.cover, radius: sizes.rowCoverRadius, ring: false),
        ),
        const SizedBox(width: 12),
        Expanded(child: _Titles(track.title, track.artistName, current: current)),
        const SizedBox(width: 4),
      ],
    ),
  );
}

class _Titles extends StatelessWidget {
  const _Titles(this.title, this.artist, {required this.current});
  final String title;
  final String? artist;
  final bool current;

  @override
  Widget build(BuildContext context) {
    final name = Words.line(title, types.trackTitle, color: current ? context.accent.text : context.palette.text);
    if (artist == null) return name;
    return Column(
      mainAxisAlignment: MainAxisAlignment.center,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        name,
        Words.line(artist!, types.trackDetail, color: context.palette.text2),
      ],
    );
  }
}

class _Row extends StatelessWidget {
  const _Row({
    required this.label,
    required this.title,
    required this.current,
    required this.gone,
    required this.onTap,
    required this.onMenu,
    required this.children,
  });
  final String label, title;
  final bool current, gone;
  final VoidCallback onTap, onMenu;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.symmetric(horizontal: 12),
    child: Opacity(
      opacity: gone ? Effects.offOpacity : 1,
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
              child: Row(children: children),
            ),
          ),
          IconPress(SottoIcons.more, label: Texts.playerMoreFor(title), iconSize: 20, onTap: onMenu),
        ],
      ),
    ),
  );
}

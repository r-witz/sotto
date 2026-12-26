import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Rows, Sotto, Track;

import '../menus/track_menu.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import 'one_stop.dart';
import 'reorder.dart';
import 'server_gone.dart';
import 'toast.dart';
import 'track_row.dart';

/// What pressing a track in a list does: it plays, or stops when it is what plays.
void playOrPause(BuildContext context, Track track, VoidCallback play) {
  final music = Music.of(context), sotto = music.sotto, player = sotto.player;
  if (player.track == track.id) return sotto.setPlaying(!player.playing);
  if (track.gone) return Toasts.of(context).show(Texts.problemFileMissing(track.title));
  if (!music.reaches(track)) return showServerGone(context, play);
  play();
}

/// A list of tracks for a scroll view. Only what can be seen is built, however long the list is.
class TrackList extends StatelessWidget {
  const TrackList(this.tracks, {this.of, this.from = Item.nothing, this.first, this.find = '', this.onRemove, this.gap, this.onPlay, super.key});
  final Rows<Track> tracks;

  /// What the tracks belong to, which is then what plays. null: the list itself.
  final Item? of;

  /// The page of the list, when only a part of it is shown and plays.
  final Item from;

  /// Shows only so many. All of them play.
  final int? first;

  /// What was searched for: it is bold.
  final String find;

  /// Takes a track out of the playlist whose list this is.
  final ValueChanged<int>? onRemove;

  /// Closes the place of a row that was removed.
  final Gap? gap;

  /// Called before a track plays.
  final ValueChanged<Track>? onPlay;

  void _play(Sotto sotto, int i) {
    onPlay?.call(tracks[i]);
    of == null ? sotto.playTracks(tracks, start: i, from: from) : sotto.play(of!, start: i);
  }

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, most = first ?? tracks.length, high = CoverTrackRow.height(context), remove = onRemove;
    return OneStop(
      rows: true,
      child: SliverFixedExtentList.builder(
        itemExtent: high,
        itemCount: most < tracks.length ? most : tracks.length,
        itemBuilder: (context, i) {
          final track = tracks[i];
          Widget row = CoverTrackRow(
            track: track,
            find: find,
            onTap: () => playOrPause(context, track, () => _play(sotto, i)),
            onMenu: () => showTrackMenu(context, track, onRemove: remove == null ? null : () => remove(i)),
          );
          if (remove != null) row = CallbackShortcuts(bindings: {const SingleActivator(LogicalKeyboardKey.delete): () => remove(i)}, child: row);
          return gap?.around(index: i, extent: high, child: row) ?? row;
        },
      ),
    );
  }
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Rows, Track;

import '../menus/track_menu.dart';
import '../music/music.dart';
import 'track_row.dart';

/// A list of tracks for a scroll view. Only what can be seen is built, however long the list is.
class TrackList extends StatelessWidget {
  const TrackList(this.tracks, {this.of, this.first, super.key});
  final Rows<Track> tracks;

  /// What the tracks belong to, which is then what plays. null: the list itself.
  final Item? of;

  /// Shows only so many. All of them play.
  final int? first;

  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, most = first ?? tracks.length;
    return SliverFixedExtentList.builder(
      itemExtent: CoverTrackRow.height(context),
      itemCount: most < tracks.length ? most : tracks.length,
      itemBuilder: (context, i) {
        final track = tracks[i];
        return CoverTrackRow(
          track: track,
          onTap: () {
            final player = sotto.player;
            if (player.track == track.id) return sotto.setPlaying(!player.playing);
            of == null ? sotto.playTracks(tracks, start: i) : sotto.play(of!, start: i);
          },
          onMenu: () => showTrackMenu(context, track),
        );
      },
    );
  }
}

import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart' show Item, Kind, Playlist, Row, Sotto;

import '../design/palette.dart';
import '../design/shadow.dart';
import 'cover.dart';
import 'glyph.dart';

/// Which covers stand for something: one for an album or an artist, four for a playlist, a heart for the liked tracks.
@immutable
final class Art {
  const Art(int cover) : covers = (cover, 0, 0, 0), round = false, liked = false;
  const Art.artist(int cover) : covers = (cover, 0, 0, 0), round = true, liked = false;
  const Art._(this.covers) : round = false, liked = false;
  const Art.liked() : covers = (0, 0, 0, 0), round = false, liked = true;

  factory Art.playlist(Playlist playlist) => switch (playlist.covers) {
    _ when playlist.id == Item.liked.id => const Art.liked(),
    [final a, final b, final c, final d, ...] => Art._((a, b, c, d)),
    final few => Art(few.firstOrNull ?? 0),
  };

  factory Art.of(Sotto sotto, Row row) => switch (row.kind) {
    Kind.artist => Art.artist(row.cover),
    Kind.playlist => switch (sotto.playlist(row.id)) {
      final playlist? => Art.playlist(playlist),
      null => Art(row.cover),
    },
    _ => Art(row.cover),
  };

  final (int, int, int, int) covers;

  /// For artists.
  final bool round;
  final bool liked;
  bool get isMosaic => covers.$4 != 0;

  @override
  bool operator ==(Object other) => other is Art && other.covers == covers && other.round == round && other.liked == liked;
  @override
  int get hashCode => Object.hash(covers, round, liked);
}

/// Draws a [Art] as large as there is room.
class Artwork extends StatelessWidget {
  const Artwork(this.picture, {this.radius = 0, this.shadows = const [], this.ring = true, this.resizes = false, super.key});
  final Art picture;
  final double radius;
  final List<Shade> shadows;

  /// See [Cover].
  final bool ring, resizes;

  @override
  Widget build(BuildContext context) {
    final (a, b, c, d) = picture.covers;
    final corner = Radius.circular(radius), all = BorderRadius.all(corner);
    if (picture.liked) {
      return Panel(
        color: context.accent.fill,
        radius: all,
        shadows: shadows,
        child: LayoutBuilder(
          builder: (context, room) => Center(
            child: Glyph(SottoIcons.heartFill, size: room.biggest.shortestSide * .42, color: context.accent.onFill),
          ),
        ),
      );
    }
    if (!picture.isMosaic) return Cover(a, radius: radius, round: picture.round, shadows: shadows, ring: ring, resizes: resizes);
    Widget part(int cover, BorderRadius corners) => Expanded(
      child: Cover(cover, corners: corners, ring: false, resizes: resizes),
    );
    return Panel(
      color: context.palette.fill,
      radius: all,
      shadows: shadows,
      child: DecoratedBox(
        position: DecorationPosition.foreground,
        decoration: BoxDecoration(
          border: ring ? Border.all(color: context.palette.coverEdge) : null,
          borderRadius: all,
        ),
        child: Column(
          children: [
            Expanded(
              child: w.Row(
                children: [
                  part(a, BorderRadius.only(topLeft: corner)),
                  part(b, BorderRadius.only(topRight: corner)),
                ],
              ),
            ),
            Expanded(
              child: w.Row(
                children: [
                  part(c, BorderRadius.only(bottomLeft: corner)),
                  part(d, BorderRadius.only(bottomRight: corner)),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SourceType;

import '../design/palette.dart';
import '../design/shadow.dart';
import '../shared/texts.dart';
import 'glyph.dart';

extension SourceWords on SourceType {
  /// What it is called, also in "Sign in to Navidrome".
  String get title => switch (this) {
    SourceType.none => '',
    SourceType.local => Texts.sourceLocal,
    SourceType.navidrome => Texts.sourceNavidrome,
    SourceType.jellyfin => Texts.sourceJellyfin,
    SourceType.plex => Texts.sourcePlex,
    SourceType.hifi => Texts.sourceHifi,
  };

  IconShape get icon => switch (this) {
    SourceType.none || SourceType.local => SottoIcons.folder,
    SourceType.navidrome => SottoIcons.navidrome,
    SourceType.jellyfin => SottoIcons.jellyfin,
    SourceType.plex => SottoIcons.plex,
    SourceType.hifi => SottoIcons.cloud,
  };
}

/// An icon on a small tile, at the left of a row.
class IconTile extends StatelessWidget {
  const IconTile(this.icon, {super.key}) : size = null, radius = null, empty = false;
  const IconTile.small(this.icon, {super.key}) : size = 40, radius = 12, empty = false;

  /// Only the outline of a tile, for a row that adds something.
  const IconTile.empty(this.icon, {super.key}) : size = null, radius = null, empty = true;
  final IconShape icon;
  final double? size, radius;
  final bool empty;

  static final _rings = <Palette, List<Shade>>{};

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Panel(
      color: empty ? const Color(0x00000000) : palette.fill,
      radius: BorderRadius.circular(radius ?? sizes.sourceIconRadius),
      shadows: empty ? palette.shadowDashed : (_rings[palette] ??= [Shade(palette.line, 0, 0, 0, 1, inset: true)]),
      child: SizedBox.square(
        dimension: size ?? sizes.sourceIcon,
        child: Center(
          child: Glyph(icon, size: sizes.sourceIconGlyph, color: palette.text),
        ),
      ),
    );
  }
}

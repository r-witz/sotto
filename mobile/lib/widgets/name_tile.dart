import 'package:flutter/widgets.dart';

import '../app/nav.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../shared/tokens.dart' show TypeStyle;
import 'artwork.dart';
import 'cover_hero.dart';
import 'press.dart';
import 'veil.dart';
import 'words.dart';

/// A cover with a name on its blurred lower part: pins, genres and decades.
class NameTile extends StatefulWidget {
  const NameTile({required this.art, required this.name, required this.onTap, this.label, this.onLongPress, this.detail, this.type, super.key}) : wide = false;
  const NameTile.wide({required this.art, required this.name, required this.onTap, this.label, this.onLongPress, this.detail, this.type, super.key})
    : wide = true;

  final Art art;
  final String name;

  /// A second line, for a number.
  final String? detail;

  /// Gets the tile, whose cover can grow into that of a page.
  final ValueChanged<CoverSource>? onTap;
  final VoidCallback? onLongPress;

  /// What a screen reader says.
  final String? label;

  /// null: the usual one for such a tile.
  final TypeStyle? type;
  final bool wide;

  @override
  State<NameTile> createState() => _NameTileState();
}

class _NameTileState extends State<NameTile> implements CoverSource {
  late Object _tag = this;
  final _name = GlobalKey(), _detail = GlobalKey();

  @override
  void fly(Object tag) => setState(() => _tag = tag);

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, wide = widget.wide, radius = wide ? sizes.wideTileRadius : sizes.pinRadius;
    // Here artists are square like everything else.
    final art = widget.art.round ? Art(widget.art.covers.$1) : widget.art;
    return Press(
      onTap: widget.onTap == null ? null : () => widget.onTap!(this),
      onLongPress: widget.onLongPress,
      label: widget.label ?? widget.name,
      shrink: Effects.tilePressScale,
      radius: BorderRadius.circular(radius),
      child: AspectRatio(
        aspectRatio: wide ? sizes.wideTileRatio : 1,
        child: Stack(
          fit: StackFit.expand,
          children: [
            CoverHero(tag: _tag, picture: art, radius: radius, shadows: palette.shadowCover),
            Veil(art, radius: radius, wide: wide, texts: [_name, if (widget.detail != null) _detail], about: (widget.name, widget.detail, widget.type)),
            Positioned(
              left: wide ? 14 : 10,
              right: 8,
              bottom: wide ? 12 : 8, // 9 in the design, whose lines are half a point less high than Flutter makes them
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Words(
                    key: _name,
                    widget.name,
                    widget.type ?? (wide ? types.wideTileTitle : types.tileTitle),
                    color: palette.tileText,
                    lines: 2,
                    largest: 1.5,
                  ),
                  if (widget.detail case final detail?)
                    Words.line(key: _detail, detail, wide ? types.tileDetail : types.decadeDetail, color: palette.tileText2, largest: 1.5),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

import 'dart:math' as math;

import 'package:flutter/widgets.dart';

import '../app/page_route.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../widgets/artwork.dart';
import '../widgets/cover_hero.dart';
import '../widgets/plates.dart';
import '../widgets/words.dart';

/// The upper part of the page of an album, an artist or a playlist: a large cover, the title, what there is to know, and the buttons.
class ItemHead extends StatelessWidget {
  const ItemHead({required this.picture, required this.title, required this.facts, required this.actions, this.link, this.plates, super.key});
  final Art picture;

  /// A [HeadTitle], or the field in which the title is changed.
  final Widget title;

  /// Below the title, close to it.
  final Widget? link;

  /// Lines of text. Empty ones are left out.
  final List<String> facts;
  final Widget actions;

  /// The covers that make a stack, for a playlist.
  final List<int>? plates;

  /// From the clock to the cover, and what a stack needs more.
  static const _top = 50.0, _stackTop = 20.0;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, stack = plates;
    final cover = CoverHero(
      tag: PlaceRoute.of(context)?.cover ?? this,
      picture: picture,
      radius: picture.round ? 9999 : sizes.albumCoverRadius,
      shadows: palette.shadowCoverAlbum,
    );
    final lines = facts.where((f) => f.isNotEmpty);
    return Padding(
      padding: EdgeInsets.fromLTRB(0, _top + sizes.heroTop + (stack == null ? 0 : _stackTop), 0, 14),
      child: Column(
        children: [
          SizedBox.square(
            dimension: math.min(MediaQuery.sizeOf(context).width * sizes.albumCoverShare, sizes.albumCoverMost),
            child: stack == null ? cover : Plates(covers: stack, large: true, child: cover),
          ),
          SizedBox(height: sizes.heroGap),
          title,
          ?link,
          for (final (i, line) in lines.indexed)
            Padding(
              padding: EdgeInsets.fromLTRB(sizes.pageMargin, link == null && i == 0 ? 6 : (i == 0 ? 0 : 5), sizes.pageMargin, 0),
              child: Words(line, types.body, color: palette.text2, align: TextAlign.center),
            ),
          const SizedBox(height: 20),
          actions,
        ],
      ),
    );
  }
}

class HeadTitle extends StatelessWidget {
  const HeadTitle(this.text, {super.key});
  final String text;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
    child: Semantics(
      header: true,
      headingLevel: 1,
      child: Words(text, types.albumTitle, color: context.palette.text, align: TextAlign.center),
    ),
  );
}

/// Buttons side by side. With large text they take a second line.
class HeadActions extends StatelessWidget {
  const HeadActions(this.buttons, {super.key});
  final List<Widget> buttons;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
    child: Wrap(
      alignment: WrapAlignment.center,
      crossAxisAlignment: WrapCrossAlignment.center,
      spacing: sizes.actionsGap,
      runSpacing: sizes.actionsGap,
      children: buttons,
    ),
  );
}

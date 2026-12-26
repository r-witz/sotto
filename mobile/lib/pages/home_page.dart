import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, EventType, Kind, Section;

import '../design/palette.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/album_grid.dart';
import '../widgets/glyph.dart';
import 'page_frame.dart';

/// The first page: albums from the library, in sections.
class HomePage extends StatelessWidget {
  const HomePage({super.key});

  static const _names = {Section.added: Texts.homeRecentlyAdded, Section.unplayed: Texts.homeNotPlayedYet, Section.forgotten: Texts.homeNotPlayedInAWhile};

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library, EventType.home},
    read: (sotto) => {
      for (final section in _names.keys)
        section: [
          for (final row in sotto.home(section, 4))
            if (row.kind == Kind.album) ?sotto.album(row.id),
        ],
    },
    builder: (context, sections) => PageFrame(
      title: Texts.homeTitle,
      slivers: [
        SliverToBoxAdapter(
          child: PageHead(
            child: Semantics(
              label: Texts.appName,
              child: Glyph(SottoIcons.wordmark, size: sizes.logoHeight, color: context.palette.text),
            ),
          ),
        ),
        for (final MapEntry(key: section, value: List<Album> albums) in sections.entries)
          if (albums.isNotEmpty) ...[SliverToBoxAdapter(child: SectionHead(_names[section]!)), AlbumGrid(albums)],
      ],
    ),
  );
}

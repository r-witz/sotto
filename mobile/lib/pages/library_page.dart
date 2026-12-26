import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType;

import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/album_grid.dart';
import '../widgets/empty.dart';
import 'page_frame.dart';

/// All albums.
class LibraryPage extends StatelessWidget {
  const LibraryPage({super.key});

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.library},
    read: (sotto) => sotto.albums(),
    builder: (context, albums) => PageFrame(
      title: Texts.navLibrary,
      slivers: [
        SliverToBoxAdapter(child: PageHead.text(context, Texts.navLibrary)),
        const SliverToBoxAdapter(child: SizedBox(height: 16)),
        if (albums.isEmpty)
          const SliverToBoxAdapter(
            child: Empty(title: Texts.scanEmptyLibrary, detail: Texts.scanEmptyLibraryDetail),
          )
        else
          AlbumGrid(albums),
      ],
    ),
  );
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album;

import '../design/palette.dart';
import '../shared/tokens.dart' show Columns;
import 'tile.dart';

/// A grid of albums for a scroll view. Only what can be seen is built, however long the list is.
class AlbumGrid extends StatelessWidget {
  const AlbumGrid(this.albums, {super.key});
  final List<Album> albums;

  @override
  Widget build(BuildContext context) {
    final page = MediaQuery.sizeOf(context).width, columns = Columns.covers(page, phone: true);
    final width = (page - 2 * sizes.pageMargin - (columns - 1) * sizes.gridColumnGap) / columns, height = AlbumTile.height(context, width);
    return SliverPadding(
      padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
      sliver: SliverGrid.builder(
        gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
          crossAxisCount: columns,
          crossAxisSpacing: sizes.gridColumnGap,
          mainAxisSpacing: sizes.gridRowGap,
          mainAxisExtent: height,
        ),
        itemCount: albums.length,
        itemBuilder: (context, i) => AlbumTile(key: ValueKey(albums[i].id), album: albums[i]),
      ),
    );
  }
}

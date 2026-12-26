import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Album, Artist, EventType, Filter, Item, Playlist, Rows, Sort, Sotto;

import '../app/back_step.dart';
import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../menus/playlist_items.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/empty.dart';
import '../widgets/fast_scroll.dart';
import '../widgets/glyph.dart';
import '../widgets/grids.dart';
import '../widgets/menu.dart';
import '../widgets/no_music.dart';
import '../widgets/search_field.dart';
import '../widgets/segments.dart';
import '../widgets/status_buttons.dart';
import 'order.dart';
import 'page_frame.dart';

/// Everything there is: the albums, the artists and the playlists, to look through, find, sort and filter.
class LibraryPage extends StatefulWidget {
  const LibraryPage({super.key});

  @override
  State<LibraryPage> createState() => _LibraryPageState();
}

class _LibraryPageState extends State<LibraryPage> {
  late final Sotto _sotto = Music.of(context).sotto;
  late final ValueNotifier<Shelf> _shelf = Nav.of(context).shelf;
  late final _orders = {
    Shelf.albums: Order.read(_sotto, Shelf.albums.name, Order.albums),
    Shelf.artists: Order.read(_sotto, Shelf.artists.name, Order.artists),
    Shelf.playlists: const Order(Sort.own, Filter.none),
  };
  final _finds = {for (final shelf in Shelf.values) shelf: TextEditingController()};

  @override
  void dispose() {
    for (final find in _finds.values) {
      find.dispose();
    }
    super.dispose();
  }

  void _set(Shelf shelf, Order order) {
    order.write(_sotto, shelf.name);
    setState(() => _orders[shelf] = order);
  }

  void _sort(Shelf shelf) {
    final order = _orders[shelf]!, all = shelf == Shelf.albums ? Order.albums : Order.artists;
    unawaited(
      showMenu(
        context,
        heading: Texts.librarySortBy,
        items: [
          for (final MapEntry(key: sort, value: name) in all.entries)
            MenuItem.choice(name, () => _set(shelf, Order(sort, order.filter)), on: order.sort == sort),
        ],
      ),
    );
  }

  void _filter(Shelf shelf) {
    final order = _orders[shelf]!;
    unawaited(
      showMenu(
        context,
        heading: Texts.libraryShowOnly,
        items: [
          for (final MapEntry(key: filter, value: name) in Order.filters(_sotto).entries)
            MenuItem.choice(name, () => _set(shelf, Order(order.sort, filter)), on: order.filter == filter),
        ],
      ),
    );
  }

  Widget _tools(Shelf shelf) {
    final order = _orders[shelf]!, filters = Order.filters(_sotto), sorts = shelf == Shelf.albums ? Order.albums : Order.artists;
    return Padding(
      padding: EdgeInsets.fromLTRB(sizes.pageMargin, 12, sizes.pageMargin, 10),
      child: Row(
        spacing: sizes.toolGap,
        children: [
          Expanded(
            child: SearchField(
              key: ValueKey(shelf),
              look: FieldLook.tools,
              text: _finds[shelf],
              hint: switch (shelf) {
                Shelf.albums => Texts.libraryFindInAlbums,
                Shelf.artists => Texts.libraryFindInArtists,
                Shelf.playlists => Texts.libraryFindInPlaylists,
              },
              onChanged: (_) => setState(() {}),
            ),
          ),
          if (shelf == Shelf.playlists)
            RoundButton.quiet(SottoIcons.plus, size: sizes.toolButton, label: Texts.navNewPlaylist, onTap: () => createPlaylist(context))
          else ...[
            RoundButton.quiet(SottoIcons.sort, size: sizes.toolButton, label: Texts.librarySort(sorts[order.sort]!), onTap: () => _sort(shelf)),
            RoundButton.quiet(
              SottoIcons.filter,
              size: sizes.toolButton,
              label: order.filter == Filter.none ? Texts.libraryFilter : Texts.libraryFilterOn(filters[order.filter]!),
              on: order.filter != Filter.none,
              onTap: () => _filter(shelf),
            ),
          ],
        ],
      ),
    );
  }

  @override
  Widget build(BuildContext context) => ValueListenableBuilder(
    valueListenable: _shelf,
    builder: (context, shelf, _) {
      final find = _finds[shelf]!.text.trim(), order = _orders[shelf]!;
      return BackStep(
        open: find.isNotEmpty,
        onBack: () => setState(_finds[shelf]!.clear),
        child: Ask<({Rows<Item> rows, bool empty})>(
          key: ValueKey(shelf),
          when: {
            EventType.library,
            if (shelf == Shelf.playlists) ...{EventType.playlists, EventType.likes},
            if (order.filter == Filter.here) EventType.downloads,
          },
          read: (sotto) {
            final Rows<Item> rows = switch (shelf) {
              Shelf.albums => sotto.albums(sort: order.sort, filter: order.filter, find: find),
              Shelf.artists => sotto.artists(sort: order.sort, filter: order.filter, find: find),
              Shelf.playlists => sotto.playlists(find: find),
            };
            return (rows: rows, empty: rows.isEmpty && find.isEmpty && order.filter == Filter.none);
          },
          builder: (context, answer) => PageFrame(
            title: Texts.navLibrary,
            head: [
              SliverToBoxAdapter(child: PageHead.text(context, Texts.navLibrary, actions: const [AwayButton(), SettingsButton()])),
              SliverToBoxAdapter(
                child: Padding(
                  padding: EdgeInsets.fromLTRB(sizes.pageMargin, 16, sizes.pageMargin, 0),
                  child: Segments(
                    names: const [Texts.navAlbums, Texts.navArtists, Texts.navPlaylists],
                    chosen: shelf.index,
                    onChoose: (i) => _shelf.value = Shelf.values[i],
                  ),
                ),
              ),
            ],
            tools: _tools(shelf),
            order: (shelf, order, find),
            places: shelf == Shelf.playlists || answer.rows.isEmpty ? null : _places(context, answer.rows, order.sort),
            slivers: [
              switch (answer.rows) {
                _ when answer.empty && shelf != Shelf.playlists => SliverToBoxAdapter(
                  child: OnceMusic(
                    page: (_) => const Empty(title: Texts.scanEmptyLibrary, detail: Texts.scanEmptyLibraryDetail),
                  ),
                ),
                Rows(isEmpty: true) => SliverToBoxAdapter(
                  child: Empty(
                    title: switch (shelf) {
                      Shelf.albums => Texts.libraryNoAlbums,
                      Shelf.artists => Texts.libraryNoArtists,
                      Shelf.playlists => Texts.libraryNoPlaylists,
                    },
                    detail: find.isEmpty ? Texts.libraryNoFilterMatch : Texts.libraryTryFewerWords,
                  ),
                ),
                final Rows<Album> albums => AlbumGrid(
                  albums,
                  find: find,
                  detail: order.sort == Sort.year ? (album) => [if (album.year > 0) '${album.year}', album.by].join(', ') : null,
                ),
                final Rows<Artist> artists => ArtistGrid(artists),
                final Rows<Playlist> playlists => PlaylistGrid(playlists, find: find),
                _ => throw StateError('No list for $shelf'),
              },
            ],
          ),
        ),
      );
    },
  );

  Places _places(BuildContext context, Rows<Item> rows, Sort sort) {
    final division = rows is Rows<Album> ? Division.albums(context) : Division.artists(context);
    final (:nameOf, :letters) = placesOf(_sotto, rows, sort);
    return Places(count: rows.length, columns: division.columns, step: division.step, top: division.top, nameOf: nameOf, letters: letters);
  }
}

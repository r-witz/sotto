import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Kind;

import '../app/place.dart';
import '../home/home_page.dart';
import '../settings/settings_page.dart';
import 'album_page.dart';
import 'artist_page.dart';
import 'library_page.dart';
import 'playlist_page.dart';
import 'search_page.dart';

/// The page that shows a place.
Widget pageOf(Place place) => switch (place) {
  TabPlace(tab: Tab.home) => const HomePage(),
  TabPlace(tab: Tab.library) => const LibraryPage(),
  TabPlace(tab: Tab.search) => const SearchPage(),
  SettingsPlace(:final part) => SettingsPage(part),
  ItemPlace(:final item, :final editing) => switch (item.kind) {
    Kind.album => AlbumPage(item.id),
    Kind.artist => ArtistPage(item.id),
    Kind.playlist => PlaylistPage(item.id, editing: editing),
    _ => throw ArgumentError('${item.kind} has no page'),
  },
};

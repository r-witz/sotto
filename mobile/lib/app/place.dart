import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

import '../backdrop/bake.dart';

/// The three tabs of the phone. Each keeps its own history.
enum Tab { home, library, search }

/// What the library tab shows.
enum Shelf { albums, artists, playlists }

/// A page of the app. To add one, add it here and in pages/pages.dart.
@immutable
sealed class Place {
  const Place();

  /// The cover that lights this page. null: that of the track that plays.
  int? cover(Sotto sotto) => null;
  BackdropKind get light => BackdropKind.library;
}

/// The first page of a tab.
final class TabPlace extends Place {
  const TabPlace(this.tab);
  final Tab tab;
}

enum SettingsPart { music, sound, look }

final class SettingsPlace extends Place {
  const SettingsPlace([this.part = SettingsPart.music]);

  /// What it shows first.
  final SettingsPart part;
}

/// The page of an album, an artist or a playlist.
final class ItemPlace extends Place {
  const ItemPlace(this.item, {this.editing = false});
  final Item item;

  /// Whether a playlist opens ready to be named and put in order.
  final bool editing;

  @override
  int? cover(Sotto sotto) => switch (item.kind) {
    Kind.album => sotto.album(item.id)?.cover,
    Kind.artist => sotto.artist(item.id)?.cover,
    _ => null,
  };

  @override
  BackdropKind get light => item.kind == Kind.playlist ? BackdropKind.library : BackdropKind.page;
}

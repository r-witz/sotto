// The library with its lists, and the pages of artists, playlists and the search, used as a finger, a keyboard and a screen reader do.
import 'dart:io';

import 'package:flutter/semantics.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/pages/album_page.dart';
import 'package:sotto_app/pages/artist_page.dart';
import 'package:sotto_app/pages/playlist_page.dart';
import 'package:sotto_app/player/mini_player.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/shared/tokens.dart' show Effects;
import 'package:sotto_app/widgets/chips.dart';
import 'package:sotto_app/widgets/fast_scroll.dart';
import 'package:sotto_app/widgets/held_row.dart';
import 'package:sotto_app/widgets/item_row.dart';
import 'package:sotto_app/widgets/reorder.dart';
import 'package:sotto_app/widgets/tile.dart';
import 'package:sotto_app/widgets/track_row.dart';

import 'support/app.dart';

void main() {
  tearDownAll(TestApp.clean);

  Finder label(String text) => find.byWidgetPredicate((w) => w is Semantics && w.properties.label == text).hitTestable();
  List<String> shown(WidgetTester tester) => [for (final tile in tester.widgetList<AlbumTile>(find.byType(AlbumTile))) tile.album.title];
  Future<void> type(TestApp app, String text) async {
    await app.tester.enterText(find.byType(EditableText).hitTestable(), text);
    await app.settle();
  }

  /// Lets the small player show something.
  Future<void> playing(TestApp app) async {
    app.sotto
      ..play(app.sotto.albums().first)
      ..setPlaying(false);
    await app.settle();
  }

  /// A playlist of six tracks, opened.
  Future<(TestApp, Playlist)> withPlaylist(WidgetTester tester) async {
    final app = await TestApp.start(tester), id = app.sotto.newPlaylist('Evening');
    app.sotto.addToPlaylist(id, app.sotto.albums()[2]);
    final playlist = app.sotto.playlist(id)!;
    await app.tap(words(Texts.navLibrary));
    await app.tap(words(Texts.searchPlaylists));
    await app.tap(words('Evening'));
    return (app, playlist);
  }

  List<String> tracks(TestApp app, Item of) => [for (final t in app.sotto.tracks(of: of)) t.title];

  for (final (name, size, theme, scale) in const [
    ('390-dark', Size(390, 844), 'dark', 1.0),
    ('360-light', Size(360, 740), 'light', 1.0),
    ('360-dark-large-text', Size(360, 740), 'dark', 2.0),
  ]) {
    testWidgets('looks: $name', (tester) async {
      final app = await TestApp.start(tester, size: size, theme: theme, textScale: scale), albums = app.sotto.albums();
      final id = app.sotto.newPlaylist('Evening');
      for (final album in albums.take(4)) {
        app.sotto.addToPlaylist(id, album);
      }
      app.sotto
        ..rememberSearch(albums[3])
        ..rememberSearch(Item(Kind.playlist, id));
      Future<void> look(String page) => expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/$page-$name.png'));
      await app.tap(words(Texts.navLibrary));
      await app.tap(words(Texts.searchArtists));
      await look('artists');
      await app.tap(words('Ada Moreau'));
      await look('artist');
      await app.back();
      await app.tap(words(Texts.searchPlaylists));
      await look('playlists');
      await app.tap(words('Evening'));
      await look('playlist');
      await app.tap(label(Texts.playerMoreFor('Evening')));
      await app.tap(words(Texts.menuEdit));
      await look('playlist-edit');
      await app.tap(words(Texts.navSearch));
      await look('search');
      await type(app, 'paper 7'); // of several equal tracks, any can be the first
      await look('search-results');
      await app.close();
    });
  }

  testWidgets('the order of a list is kept, and each list has its own', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navLibrary));
    expect(shown(tester).first, 'First Light', reason: 'the newest first');
    await app.tap(label(Texts.librarySort(Texts.librarySortAdded)));
    await app.tap(words(Texts.librarySortYear));
    expect(shown(tester).first, 'North');
    expect(app.sotto.note('library.albums.sort'), Sort.year.name);
    await app.tap(words(Texts.searchArtists));
    expect(label(Texts.librarySort(Texts.librarySortName)), findsOneWidget);
    await app.tap(words(Texts.searchAlbums));
    expect(shown(tester).first, 'North');
    await app.close();
  });

  testWidgets('a filter that hides everything says so', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navLibrary));
    await app.tap(label(Texts.libraryFilter));
    await app.tap(words(Texts.libraryFilterHighResolution));
    expect(words(Texts.libraryNoFilterMatch), findsOneWidget);
    expect(label(Texts.libraryFilterOn(Texts.libraryFilterHighResolution)), findsOneWidget);
    await app.close();
  });

  testWidgets('finding in a list, and Back to the whole list', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navLibrary));
    await type(app, 'moreau');
    expect(shown(tester).toSet(), {'Paper Boats', 'Both Sides'});
    await type(app, 'no such thing');
    expect(words(Texts.libraryNoAlbums), findsOneWidget);
    expect(await app.back(), isTrue);
    expect(shown(tester).first, 'First Light');
    expect(words(Texts.navLibrary), findsWidgets);
    await app.close();
  });

  testWidgets('the bar at the side is pulled through a long list', (tester) async {
    final app = await TestApp.start(tester, more: 60);
    await app.tap(words(Texts.navLibrary));
    await app.tap(label(Texts.librarySort(Texts.librarySortAdded)));
    await app.tap(words(Texts.librarySortTitle));
    final list = find.byType(CustomScrollView).hitTestable();
    await tester.drag(list, const Offset(0, -60));
    await tester.pump(const Duration(milliseconds: 100));
    final bar = tester.getRect(find.byType(FastScroll)), finger = await tester.startGesture(bar.topRight + const Offset(-10, 20));
    await tester.pump(const Duration(milliseconds: 50));
    expect(words('A'), findsOneWidget);
    await finger.moveBy(Offset(0, bar.height / 2));
    await tester.pump(const Duration(milliseconds: 50));
    expect(words('A'), findsNothing);
    await finger.moveBy(Offset(0, bar.height));
    await tester.pump(const Duration(milliseconds: 50));
    expect(words('Z'), findsOneWidget);
    await finger.up();
    await app.settle();
    expect(shown(tester).last, 'Z album 59');
    await app.close();
  });

  testWidgets('an artist has their most played, their albums and a way on', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navLibrary));
    await app.tap(words(Texts.searchArtists));
    await app.tap(words('Ada Moreau'));
    expect(find.byType(ArtistPage).hitTestable(), findsOneWidget);
    await tester.scrollUntilVisible(words('Both Sides'), 200, scrollable: find.byType(Scrollable).hitTestable().first);
    await app.settle();
    await app.tap(words('Both Sides'));
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    await tester.scrollUntilVisible(words(Texts.albumDisc(2)), 200, scrollable: find.byType(Scrollable).hitTestable().first);
    expect(words(Texts.albumDisc(1)), findsOneWidget);
    await app.close();
  });

  testWidgets('what has no artist or no album', (tester) async {
    final app = await TestApp.start(tester, odd: true);
    await app.tap(words(Texts.navLibrary));
    await type(app, 'tape');
    Finder tile(String album) => find.byWidgetPredicate((it) => it is AlbumTile && it.album.title == album);
    expect(find.descendant(of: tile('Lost Tape'), matching: words(Texts.unknownArtist)), findsOneWidget);
    expect(find.descendant(of: tile('Mixed Tape'), matching: words(Texts.unknownVariousArtists)), findsOneWidget);
    await app.tap(words(Texts.searchArtists));
    await app.tap(words('The Lanterns'));
    await tester.scrollUntilVisible(words(Texts.unknownWithoutAlbum), 200, scrollable: find.byType(Scrollable).hitTestable().first);
    await app.settle();
    expect(words('Loose Track'), findsWidgets);
    await app.tap(words(Texts.navSearch));
    await type(app, 'bare');
    expect(words(Texts.unknownArtist), findsOneWidget);
    expect(words(Texts.searchTrackBy(Texts.unknownArtist)), findsOneWidget);
    await app.close();
  });

  testWidgets('a new playlist is named, deleted and brought back', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navLibrary));
    await app.tap(words(Texts.searchPlaylists));
    await app.tap(label(Texts.menuNewPlaylist));
    expect(find.byType(PlaylistPage).hitTestable(), findsOneWidget);
    final field = tester.widget<EditableText>(find.byType(EditableText).hitTestable());
    expect(field.focusNode.hasFocus, isTrue);
    expect(field.controller.selection.textInside(field.controller.text), Texts.playlistNewName);
    await type(app, 'Rain');
    expect(await app.back(), isTrue);
    expect(find.byType(PlaylistPage).hitTestable(), findsOneWidget, reason: 'Back ends the editing first');
    expect(app.sotto.playlists().map((p) => p.title), contains('Rain'));
    expect(words(Texts.playlistEmpty), findsOneWidget);
    await app.tap(label(Texts.playerMoreFor('Rain')));
    expect(words(Texts.menuPlayNext), findsNothing);
    await app.tap(words(Texts.menuDelete));
    expect(find.byType(PlaylistPage).hitTestable(), findsNothing);
    expect(app.sotto.playlists().map((p) => p.title), isNot(contains('Rain')));
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyZ);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await app.settle();
    expect(app.sotto.playlists().map((p) => p.title), contains('Rain'));
    await app.close();
  });

  testWidgets('an empty name keeps the old one', (tester) async {
    final (app, playlist) = await withPlaylist(tester);
    await app.tap(label(Texts.playerMoreFor('Evening')));
    await app.tap(words(Texts.menuEdit));
    await type(app, '  ');
    await app.tap(words(Texts.playlistDone));
    expect(app.sotto.playlist(playlist.id)!.title, 'Evening');
    await app.close();
  });

  testWidgets('tracks are removed, brought back and dragged', (tester) async {
    final (app, playlist) = await withPlaylist(tester);
    final before = tracks(app, playlist);
    await app.tap(label(Texts.playerMoreFor('Evening')));
    await app.tap(words(Texts.menuEdit));
    await tester.drag(find.byType(CustomScrollView).hitTestable(), const Offset(0, -330));
    await app.settle();
    await app.tap(label(Texts.playlistRemoveTrack(before[1])).first);
    expect(tracks(app, playlist), [before[0], ...before.sublist(2)]);
    await app.tap(words(Texts.messageUndo));
    expect(tracks(app, playlist), before);

    final handles = find.byType(ReorderHandle), high = tester.getSize(find.byType(EditTrackRow).first).height;
    final finger = await tester.startGesture(tester.getCenter(handles.at(0)));
    await tester.pump(const Duration(milliseconds: 20));
    for (var i = 0; i < 8; i++) {
      await finger.moveBy(Offset(0, high * 2.1 / 8));
      await tester.pump(const Duration(milliseconds: 40));
    }
    await tester.pump(const Duration(milliseconds: 300));
    expect(tracks(app, playlist), before, reason: 'the library hears of it at the end');
    await finger.up();
    await app.settle();
    expect(tracks(app, playlist), [before[1], before[2], before[0], ...before.sublist(3)]);
    await app.close();
  });

  testWidgets('the page scrolls while a track is held at its edge', (tester) async {
    final (app, playlist) = await withPlaylist(tester);
    for (final album in app.sotto.albums()) {
      app.sotto.addToPlaylist(playlist.id, album);
    }
    await playing(app);
    final before = tracks(app, playlist);
    await app.tap(label(Texts.playerMoreFor('Evening')));
    await app.tap(words(Texts.menuEdit));
    await tester.drag(find.byType(CustomScrollView).hitTestable(), const Offset(0, -330));
    await app.settle();
    final player = tester.getTopLeft(find.byType(MiniPlayer)).dy, at = tester.getCenter(find.byType(ReorderHandle).first);
    final held = find.ancestor(of: find.text(before[0], findRichText: true), matching: find.byType(EditTrackRow));
    Future<void> hold(TestGesture finger, double y) async {
      await finger.moveTo(Offset(at.dx, y));
      for (var i = 0; i < 400; i++) {
        await tester.pump(const Duration(milliseconds: 16));
      }
    }

    final finger = await tester.startGesture(at);
    await tester.pump(const Duration(milliseconds: 20));
    await finger.moveBy(const Offset(0, 20));
    await tester.pump(const Duration(milliseconds: 20));
    await hold(finger, player);
    expect(tester.getBottomLeft(held.last).dy, lessThanOrEqualTo(player), reason: 'the row stays above the small player');
    await finger.up();
    await app.settle();
    expect(tracks(app, playlist), [...before.sublist(1), before[0]]);
    expect(tester.binding.hasScheduledFrame, isFalse);
    await app.close();
  });

  testWidgets('a screen reader and the arrow keys move tracks', (tester) async {
    final reader = tester.ensureSemantics();
    final (app, playlist) = await withPlaylist(tester);
    await playing(app);
    final before = tracks(app, playlist);
    await app.tap(label(Texts.playerMoreFor('Evening')));
    await app.tap(words(Texts.menuEdit));
    await tester.drag(find.byType(CustomScrollView).hitTestable(), const Offset(0, -330));
    await app.settle();
    final node = tester.getSemantics(find.byType(EditTrackRow).first), ids = node.getSemanticsData().customSemanticsActionIds!;
    final names = {for (final id in ids) CustomSemanticsAction.getAction(id)!.label: id};
    expect(names.keys, {Texts.playlistRemoveTrack(before[0]), Texts.menuMoveDown});
    tester.binding.performSemanticsAction(
      SemanticsActionEvent(type: SemanticsAction.customAction, nodeId: node.id, viewId: tester.view.viewId, arguments: names[Texts.menuMoveDown]),
    );
    await app.settle();
    expect(tracks(app, playlist).take(2), [before[1], before[0]]);

    // The focus goes with the row, also to where the page has to scroll.
    Finder handle(String title) => find.byWidgetPredicate((it) => it is ReorderHandle && it.label == Texts.playlistMoveTrack(title));
    Focus.of(tester.element(find.descendant(of: handle(before[0]), matching: find.byType(HoldListener)))).requestFocus();
    await app.settle();
    for (var i = 2; i < before.length; i++) {
      await tester.sendKeyEvent(LogicalKeyboardKey.arrowDown);
      await app.settle();
      expect(tracks(app, playlist).indexOf(before[0]), i);
    }
    expect(tester.getBottomLeft(handle(before[0])).dy, lessThan(tester.getTopLeft(find.byType(MiniPlayer)).dy));
    final left = [...tracks(app, playlist)..removeLast()];
    await tester.sendKeyEvent(LogicalKeyboardKey.delete);
    await app.settle();
    expect(tracks(app, playlist), left);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.arrowUp);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    await app.settle();
    expect(tracks(app, playlist).indexOf(left.last), left.length - 2, reason: 'after a track is removed, the next one has the focus');
    await app.close();
    reader.dispose();
  });

  testWidgets('a track that is gone stays in its playlist, pale, and says so', (tester) async {
    final folder = TestApp.newFolder();
    for (final file in Directory('${TestApp.music}/1').listSync().whereType<File>()) {
      file.copySync('${folder.path}/${file.uri.pathSegments.last}');
    }
    final app = await TestApp.start(
      tester,
      begin: (sotto) async {
        sotto
          ..use(SourceType.local)
          ..addFolder(folder.path);
        await happens(() => !sotto.scanState.running && sotto.albums().length == 1);
      },
    );
    final id = app.sotto.newPlaylist('Evening');
    app.sotto.addToPlaylist(id, app.sotto.albums().first);
    await app.tap(words(Texts.navLibrary));
    await app.tap(words(Texts.searchPlaylists));
    await app.tap(words('Evening'));
    double seen(String title) => tester.widget<Opacity>(find.ancestor(of: words(title), matching: find.byType(Opacity)).first).opacity;
    expect(seen('Track 1'), 1);

    File('${folder.path}/100.wav').deleteSync();
    app.sotto.scan();
    await app.until(() => app.sotto.tracks(of: Item(Kind.playlist, id)).first.gone, what: 'The scan');
    await app.settle();
    expect(seen('Track 1'), Effects.offOpacity);
    expect(seen('Track 2'), 1);
    await app.tap(words('Track 1'));
    expect(words(Texts.problemFileMissing('Track 1')), findsOneWidget);
    expect(app.sotto.player.playing, isFalse);
    await app.close();
  });

  testWidgets('a track is added to a playlist and removed by its menu', (tester) async {
    final (app, playlist) = await withPlaylist(tester);
    final before = tracks(app, playlist);
    await app.tap(label(Texts.playerMoreFor(before[0])).first);
    await app.tap(words(Texts.menuRemoveFromPlaylist));
    expect(tracks(app, playlist), before.sublist(1));
    await tester.pump(const Duration(seconds: 8)); // the message lies over the menu
    await app.settle();
    await app.tap(label(Texts.playerMoreFor(before[1])).first);
    await app.tap(words(Texts.menuPlaylist));
    await app.tap(words('Evening').hitTestable().last);
    expect(tracks(app, playlist), [...before.sublist(1), before[1]]);
    await app.close();
  });

  testWidgets('finding in a playlist', (tester) async {
    final (app, _) = await withPlaylist(tester);
    await app.tap(label(Texts.libraryFindInThisPlaylist));
    await type(app, 'track 3');
    expect(find.byType(CoverTrackRow).hitTestable(), findsOneWidget);
    await type(app, 'no such thing');
    expect(words(Texts.libraryNoTrackMatches), findsOneWidget);
    expect(await app.back(), isTrue);
    expect(find.byType(CoverTrackRow).hitTestable(), findsWidgets);
    expect(find.byType(EditableText).hitTestable(), findsNothing);
    await app.close();
  });

  testWidgets('a search shows its groups, remembers what was opened, and goes back', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navSearch).last);
    expect(words(Texts.searchYourGenres), findsOneWidget);
    await type(app, 'paper');
    expect(words(Texts.searchBestMatch), findsOneWidget);
    expect(words(Texts.searchAlbumBy('Ada Moreau')), findsOneWidget);
    await app.tap(words('Paper Boats').first);
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    await app.back();
    await app.back();
    expect(words(Texts.searchRecent), findsOneWidget);
    expect(find.byType(ItemRow), findsOneWidget);
    await app.tap(label(Texts.searchRemoveRecent('Paper Boats')));
    expect(find.byType(ItemRow), findsNothing);
    expect(app.sotto.recentSearches, isEmpty);
    await app.close();
  });

  testWidgets('one kind of results, lyrics from their line, and nothing found', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navSearch).last);
    await type(app, 'line');
    // Lyrics are read after the tracks.
    for (var i = 0; i < 20 && words(Texts.searchInLyrics).evaluate().isEmpty; i++) {
      await app.settle();
    }
    await app.tap(words('The first line'));
    expect(app.sotto.player.playing, isTrue);
    expect(Sotto.positionOf(app.sotto.player), greaterThanOrEqualTo(const Duration(seconds: 1)));
    app.sotto.setPlaying(false);
    await type(app, 'lanterns');
    expect(find.byType(Chips), findsOneWidget);
    await app.tap(find.descendant(of: find.byType(Chips), matching: words(Texts.searchAlbums)));
    expect(words(Texts.searchTracks), findsOneWidget, reason: 'only its chip');
    expect(shown(tester).toSet(), {'First Light', 'North'});
    await type(app, 'qqqq');
    expect(words(Texts.searchNoResults('qqqq')), findsOneWidget);
    await app.close();
  });

  testWidgets('a decade shows its albums', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words(Texts.navSearch).last);
    await tester.scrollUntilVisible(words('1990s'), 200, scrollable: find.byType(Scrollable).hitTestable().first);
    await app.settle();
    await app.tap(words('1990s'));
    expect(shown(tester), ['Both Sides']);
    expect(await app.back(), isTrue);
    expect(words('1990s'), findsOneWidget);
    await app.close();
  });
}

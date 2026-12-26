// Walks through the app as a finger, a back button and a screen reader do.
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto_app/pages/album_page.dart';
import 'package:sotto_app/pages/library_page.dart';
import 'package:sotto_app/player/mini_player.dart';
import 'package:sotto_app/player/now_playing.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/buttons.dart';
import 'package:sotto_app/widgets/tile.dart';

import 'support/app.dart';

void main() {
  tearDownAll(TestApp.clean);

  Future<void> openAlbum(TestApp app) async {
    await app.tap(words('Library').last);
    await app.tap(find.byType(AlbumTile).hitTestable().first);
  }

  testWidgets('back takes away what lies on top, and then leaves the app', (tester) async {
    final app = await TestApp.start(tester);
    await openAlbum(app);
    await app.tap(find.byType(MainButton));
    await app.tap(find.byType(MiniPlayer));
    expect(find.byType(NowPlaying).hitTestable(), findsOneWidget);
    await app.tap(find.byType(RoundButton).hitTestable().last);
    expect(words(Texts.menuAddToQueue), findsWidgets);

    expect(await app.back(), isTrue);
    expect(words(Texts.menuAddToQueue), findsNothing);
    expect(find.byType(NowPlaying).hitTestable(), findsOneWidget);
    expect(await app.back(), isTrue);
    expect(find.byType(NowPlaying).hitTestable(), findsNothing);
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    expect(await app.back(), isTrue);
    expect(find.byType(LibraryPage).hitTestable(), findsOneWidget);
    await app.close();
  });

  testWidgets('a tab keeps its page and how far it was scrolled', (tester) async {
    final app = await TestApp.start(tester);
    await openAlbum(app);
    await tester.drag(find.byType(CustomScrollView).hitTestable(), const Offset(0, -300));
    await app.settle();
    double place() => tester.state<ScrollableState>(find.descendant(of: find.byType(AlbumPage), matching: find.byType(Scrollable)).first).position.pixels;
    final before = place();
    expect(before, greaterThan(100));
    await app.tap(words('Search').last);
    expect(find.byType(AlbumPage).hitTestable(), findsNothing);
    await app.tap(words('Library').hitTestable().last);
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    expect(place(), before);
    await app.close();
  });

  testWidgets('nothing is drawn while nothing changes', (tester) async {
    final app = await TestApp.start(tester);
    await openAlbum(app);
    expect(tester.binding.hasScheduledFrame, isFalse);
    await app.tap(find.byType(MainButton));
    app.sotto.setPlaying(false);
    await app.settle();
    expect(tester.binding.hasScheduledFrame, isFalse);
    await app.close();
  });

  testWidgets('search finds albums and tracks', (tester) async {
    final app = await TestApp.start(tester);
    await app.tap(words('Search').last);
    await tester.enterText(find.byType(EditableText), 'paper');
    await app.settle();
    expect(words('Paper Boats').hitTestable(), findsWidgets);
    await tester.enterText(find.byType(EditableText), 'nothing has this name');
    await app.settle();
    expect(words(Texts.searchNoResults('nothing has this name')), findsOneWidget);
    await app.close();
  });

  for (final scale in const [1.3, 2.0]) {
    testWidgets('texts of the system at $scale fit', (tester) async {
      final app = await TestApp.start(tester, size: const Size(360, 740), textScale: scale);
      await openAlbum(app);
      await tester.ensureVisible(find.byType(MainButton));
      await app.settle();
      await app.tap(find.byType(MainButton));
      await app.tap(find.byType(MiniPlayer));
      await app.close();
    });
  }

  testWidgets('with less motion a page is there at once', (tester) async {
    final app = await TestApp.start(tester, lessMotion: true);
    await app.tap(words('Library').last);
    await tester.tap(find.byType(AlbumTile).hitTestable().first);
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 160));
    await tester.pump();
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    await app.close();
  });

  testWidgets('a screen reader goes from the page to the small player and then to the tabs', (tester) async {
    final reader = tester.ensureSemantics(), app = await TestApp.start(tester);
    await openAlbum(app);
    await app.tap(find.byType(MainButton));
    List<String> read() => [
      for (final node in tester.semantics.simulatedAccessibilityTraversal())
        if (node.getSemanticsData() case final data when data.label.isNotEmpty) data.label,
    ];
    const dock = [Texts.playerPause, Texts.playerNext, Texts.navHome, Texts.navLibrary, Texts.navSearch];
    final album = read();
    expect(album.take(3), [Texts.navBack, Texts.albumMore, 'First Light']);
    expect(album.sublist(album.length - 6), ['Track 1, The Lanterns', ...dock]);
    await app.tap(words('Home').last);
    final home = read();
    expect(home.first, Texts.appName);
    expect(home.sublist(home.length - 6), ['Track 1, The Lanterns', ...dock]);
    await app.tap(find.byType(MiniPlayer));
    expect(read().take(2), [Texts.playerClose, Texts.playerNowPlaying]);
    expect(read(), isNot(contains(Texts.navHome)));
    await app.tap(find.byType(RoundButton).hitTestable().last);
    expect(read().first, startsWith('Track 1'));
    expect(read().last, Texts.dialogClose);
    reader.dispose();
    await app.close();
  });

  testWidgets('a grid is one stop for Tab, and the arrows move inside it', (tester) async {
    final app = await TestApp.start(tester);
    await openAlbum(app);
    await app.tap(find.byType(MainButton));
    app.sotto.setPlaying(false);
    await tester.binding.handlePopRoute();
    await app.settle();
    T? focused<T extends Widget>() => FocusManager.instance.primaryFocus!.context!.findAncestorWidgetOfExactType<T>();
    Future<void> tab() async {
      await tester.sendKeyEvent(LogicalKeyboardKey.tab);
      await app.settle();
    }

    var stops = 0;
    while (focused<AlbumTile>() == null) {
      await tab();
      expect(++stops, lessThan(12));
    }
    final first = focused<AlbumTile>()!.album;
    await tester.sendKeyEvent(LogicalKeyboardKey.arrowRight);
    await app.settle();
    final second = focused<AlbumTile>()!.album;
    expect(second, isNot(first));
    await tab();
    expect(focused<AlbumTile>(), isNull);
    expect(focused<MiniPlayer>(), isNotNull);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.shiftLeft);
    await tab();
    await tester.sendKeyUpEvent(LogicalKeyboardKey.shiftLeft);
    expect(focused<AlbumTile>()?.album, second);
    await app.close();
  });

  testWidgets('buttons are named and large enough', (tester) async {
    final reader = tester.ensureSemantics(), app = await TestApp.start(tester);
    await openAlbum(app);
    await app.tap(find.byType(MainButton));
    await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
    await app.tap(find.byType(MiniPlayer));
    await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
    reader.dispose();
    await app.close();
  });
}

// The home page in its states, and editing it as a finger and a screen reader do.
import 'package:flutter/semantics.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/home/handle.dart';
import 'package:sotto_app/home/home_page.dart';
import 'package:sotto_app/pages/album_page.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/item_row.dart';
import 'package:sotto_app/widgets/name_tile.dart';
import 'package:sotto_app/widgets/toggle.dart';

import 'support/app.dart';

void main() {
  tearDownAll(TestApp.clean);

  Finder label(String text) => find.byWidgetPredicate((w) => w is Semantics && w.properties.label == text);
  List<Item> pins(TestApp app) => [for (final pin in app.sotto.pins) Item(pin.kind, pin.id)];

  Future<TestApp> withPins(WidgetTester tester, {String theme = 'dark'}) async {
    final app = await TestApp.start(tester, theme: theme), albums = app.sotto.albums(), artist = app.sotto.artists().first;
    for (final item in [albums[0], Item(artist.kind, artist.id), albums[1], albums[3]]) {
      app.sotto.pin(item, true);
    }
    // One that is in Recent, and is not playing any more.
    app.sotto
      ..addToPlaylist(app.sotto.newPlaylist('Sunday, slowly'), albums[2])
      ..play(albums[4])
      ..play(albums[2])
      ..setPlaying(false);
    await app.settle();
    return app;
  }

  testWidgets('on the first day the library is offered', (tester) async {
    final app = await TestApp.start(tester);
    expect(words(Texts.homeFromYourLibrary), findsOneWidget);
    expect(label(Texts.homeEdit), findsNothing);
    await app.tap(words(Texts.homeShuffleAll));
    expect(app.sotto.player.playing, isTrue);
    await app.close();
  });

  for (final theme in ['dark', 'light']) {
    testWidgets('looks: $theme', (tester) async {
      final app = await withPins(tester, theme: theme);
      Future<void> look(String page) => expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/$page-390-$theme.png'));
      await look('home-pins');
      await app.tap(label(Texts.homeEdit));
      await look('home-edit');
      await app.tap(words(Texts.homePinSomething));
      await look('home-choose-pin');
      await app.close();
    });
  }

  testWidgets('a pin opens its page', (tester) async {
    final app = await withPins(tester);
    await app.tap(find.byType(NameTile).first);
    expect(find.byType(AlbumPage).hitTestable(), findsOneWidget);
    await app.close();
  });

  testWidgets('a pin can be taken away, and that taken back', (tester) async {
    final app = await withPins(tester), before = pins(app), name = app.sotto.pins.first.title;
    await app.tap(label(Texts.homeEdit));
    await app.tap(label(Texts.homeUnpin(name)));
    expect(pins(app), before.sublist(1));
    await app.tap(words(Texts.messageUndo));
    expect(pins(app), before);
    expect(await app.back(), isTrue, reason: 'back ends the editing first');
    expect(label(Texts.homeEdit), findsOneWidget);
    await app.close();
  });

  testWidgets('a pin is dragged to another place', (tester) async {
    final app = await withPins(tester), before = pins(app);
    await app.tap(label(Texts.homeEdit));
    final handles = find.byType(Handle), finger = await tester.startGesture(tester.getCenter(handles.at(0)));
    await finger.moveBy(const Offset(12, 0));
    await finger.moveTo(tester.getCenter(handles.at(2)));
    await tester.pump(const Duration(milliseconds: 300));
    expect(pins(app), before, reason: 'the library hears of it at the end');
    await finger.up();
    await app.settle();
    expect(pins(app), [before[1], before[2], before[0], before[3]]);
    await app.close();
  });

  testWidgets('a section is dragged below another', (tester) async {
    final app = await withPins(tester);
    await app.tap(label(Texts.homeEdit));
    final grip = find.descendant(of: find.byType(HomePage), matching: find.byType(Handle)).at(pins(app).length);
    await tester.ensureVisible(grip);
    await app.settle();
    final before = app.sotto.homeOrder, at = tester.getCenter(grip), finger = await tester.startGesture(at);
    await finger.moveBy(const Offset(0, 10));
    await finger.moveBy(const Offset(0, 1));
    await tester.pump();
    // The one that is lifted is drawn above the others.
    final lifted = find.byType(Handle).last;
    expect((tester.getCenter(lifted).dy - at.dy - 11).abs(), lessThan(1), reason: 'the handle stays under the finger');
    await finger.moveBy(const Offset(0, 134));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 300));
    expect((tester.getCenter(lifted).dy - at.dy - 145).abs(), lessThan(1));
    await expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/home-section-moving-390-dark.png'));
    await finger.up();
    await app.settle();
    expect(app.sotto.homeOrder.map((s) => s.$1).take(2), [before[1].$1, before[0].$1]);
    await app.close();
  });

  testWidgets('a section is switched off, and comes last when the page is edited again', (tester) async {
    final app = await withPins(tester);
    await app.tap(label(Texts.homeEdit));
    await tester.ensureVisible(find.byType(Toggle).first);
    await app.settle();
    final first = app.sotto.homeOrder.first.$1;
    await app.tap(find.byType(Toggle).first);
    expect(app.sotto.homeOrder.first, (first, false));
    await app.tap(words(Texts.homeDone));
    await tester.drag(find.byType(HomePage), const Offset(0, 600));
    await app.settle();
    await app.tap(label(Texts.homeEdit));
    expect(app.sotto.homeOrder.last, (first, false));
    await app.close();
  });

  testWidgets('a screen reader can move pins and sections', (tester) async {
    final reader = tester.ensureSemantics(), app = await withPins(tester), before = pins(app);
    await app.tap(label(Texts.homeEdit));
    final node = tester.getSemantics(find.byType(Handle).first);
    expect(node.getSemanticsData().customSemanticsActionIds?.map((i) => CustomSemanticsAction.getAction(i)!.label), [Texts.menuMoveDown]);
    tester.binding.performSemanticsAction(
      SemanticsActionEvent(
        type: SemanticsAction.customAction,
        nodeId: node.id,
        viewId: tester.view.viewId,
        arguments: node.getSemanticsData().customSemanticsActionIds!.single,
      ),
    );
    await app.settle();
    expect(pins(app).take(2), [before[1], before[0]]);
    await app.close();
    reader.dispose();
  });

  testWidgets('the list to choose from finds things and pins them', (tester) async {
    final app = await withPins(tester);
    await app.tap(label(Texts.homeEdit));
    await app.tap(words(Texts.homePinSomething));
    await tester.enterText(find.byType(EditableText), 'both');
    await app.settle();
    await app.tap(find.byType(ItemRow).hitTestable().first);
    expect(app.sotto.pins.last.title, 'Both Sides');
    await app.tap(find.byType(ItemRow).hitTestable().first);
    expect(app.sotto.pins.length, 4);
    await tester.enterText(find.byType(EditableText), 'no such thing');
    await app.settle();
    expect(words(Texts.pinNothingFound), findsOneWidget);
    await app.close();
  });
}

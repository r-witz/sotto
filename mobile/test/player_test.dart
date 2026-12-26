// The small and the full player: swiping, what comes next, the lyrics and the keys of a keyboard.
import 'package:flutter/semantics.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart' show Sotto;
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/player/lyrics_view.dart';
import 'package:sotto_app/player/mini_player.dart';
import 'package:sotto_app/player/now_playing.dart';
import 'package:sotto_app/player/queue_view.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/reorder.dart';

import 'support/app.dart';

void main() {
  tearDownAll(TestApp.clean);

  Finder label(String text) => find.byWidgetPredicate((w) => w is Semantics && w.properties.label == text);
  List<String> next(TestApp app) {
    final queue = app.sotto.queue;
    return [for (final track in queue.tracks.skip(queue.current + 1)) track.title];
  }

  /// Plays the first album from its second track, paused.
  Future<TestApp> playing(WidgetTester tester, {int start = 1}) async {
    final app = await TestApp.start(tester);
    app.sotto
      ..play(app.sotto.albums().first, start: start)
      ..setPlaying(false);
    await app.settle();
    return app;
  }

  testWidgets('a swipe over the small player changes the track', (tester) async {
    final app = await playing(tester);
    Future<void> swipe(double by) async {
      await tester.timedDrag(
        find.descendant(of: find.byType(MiniPlayer), matching: words(app.sotto.track(app.sotto.player.track)!.title)),
        Offset(by, 0),
        const Duration(milliseconds: 200),
      );
      await app.settle();
    }

    String title() => app.sotto.track(app.sotto.player.track)!.title;
    await swipe(-120);
    expect(title(), 'Track 3');
    await swipe(120);
    expect(title(), 'Track 2');
    await swipe(40);
    expect(title(), 'Track 2', reason: 'too short');
    expect(find.byType(NowPlaying), findsNothing);
    await app.close();
  });

  testWidgets('what comes next can be removed, cleared and moved', (tester) async {
    final app = await playing(tester), all = next(app);
    await app.tap(find.byType(MiniPlayer));
    await app.tap(label(Texts.playerUpNext));
    await app.tap(label(Texts.playerRemoveFromQueue(all.first)));
    expect(next(app), all.sublist(1));
    await app.tap(words(Texts.messageUndo));
    expect(next(app), all);
    await app.tap(label(Texts.playerClearQueue));
    expect(next(app), isEmpty);
    expect(words(Texts.playerNothingUpNext), findsOneWidget);
    await app.tap(words(Texts.messageUndo));
    expect(next(app), all);

    final grips = find.byType(ReorderHandle), finger = await tester.startGesture(tester.getCenter(grips.at(0)));
    await tester.pump(const Duration(milliseconds: 100));
    for (var i = 0; i < 13; i++) {
      await finger.moveBy(const Offset(0, 10));
      await tester.pump(const Duration(milliseconds: 40));
    }
    await expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/queue-moving-390-dark.png'));
    await finger.up();
    await app.settle();
    expect(next(app).take(3), [all[1], all[2], all[0]]);
    await app.close();
  });

  testWidgets('a screen reader finds one stop for each track in the queue', (tester) async {
    final reader = tester.ensureSemantics(), app = await playing(tester), all = next(app);
    await app.tap(find.byType(MiniPlayer));
    await app.tap(label(Texts.playerUpNext));
    final row = find.semantics.byPredicate((n) => n.label.startsWith('${all.first},')).evaluate().single, data = row.getSemanticsData();
    final actions = {for (final id in data.customSemanticsActionIds!) CustomSemanticsAction.getAction(id)!.label: id};
    expect(actions.keys.toSet(), {Texts.playerRemoveFromQueue(all.first), Texts.menuMoveDown});
    tester.binding.performSemanticsAction(
      SemanticsActionEvent(type: SemanticsAction.customAction, nodeId: row.id, viewId: tester.view.viewId, arguments: actions[Texts.menuMoveDown]),
    );
    await app.settle();
    expect(next(app).take(2), [all[1], all[0]]);
    await app.close();
    reader.dispose();
  });

  testWidgets('a line of the lyrics plays from there', (tester) async {
    final app = await playing(tester, start: 0);
    await app.tap(find.byType(MiniPlayer));
    await app.tap(label(Texts.playerLyrics));
    await app.tap(words('The second line'));
    expect(Sotto.positionOf(app.sotto.player).inSeconds, 20);
    await app.close();
  });

  testWidgets('keys work everywhere, but not while typing', (tester) async {
    final app = await playing(tester);
    Future<void> key(LogicalKeyboardKey key) async {
      await tester.sendKeyEvent(key);
      await app.settle();
    }

    await key(LogicalKeyboardKey.keyQ);
    expect(find.byType(QueueView), findsOneWidget);
    await key(LogicalKeyboardKey.keyL);
    expect(find.byType(LyricsView), findsOneWidget);
    await key(LogicalKeyboardKey.keyF);
    expect(find.byType(NowPlaying), findsNothing);
    await key(LogicalKeyboardKey.space);
    expect(app.sotto.player.playing, isTrue);
    await key(LogicalKeyboardKey.space);
    final at = Sotto.positionOf(app.sotto.player);
    await key(LogicalKeyboardKey.arrowRight);
    expect(Sotto.positionOf(app.sotto.player) - at, const Duration(seconds: 10));
    await key(LogicalKeyboardKey.arrowLeft);
    expect(Sotto.positionOf(app.sotto.player), at);
    await key(LogicalKeyboardKey.slash);
    await app.tap(find.byType(EditableText));
    await key(LogicalKeyboardKey.space);
    expect(app.sotto.player.playing, isFalse);
    await app.close();
  });
}

import 'dart:io';

import 'package:flutter/scheduler.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:sotto/flutter.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/app/back.dart';
import 'package:sotto_app/design/shadow.dart';
import 'package:sotto_app/player/mini_player.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/buttons.dart';
import 'package:sotto_app/widgets/fast_scroll.dart';
import 'package:sotto_app/widgets/tile.dart';
import 'package:sotto_app/widgets/words.dart';

/// Measures how long the frames of the app take while a finger scrolls, opens an album and pulls up the player. Run it in profile mode only, with a
/// library already in place: see README.md.
void main() {
  final binding = IntegrationTestWidgetsFlutterBinding.ensureInitialized()..framePolicy = LiveTestWidgetsFlutterBindingFramePolicy.fullyLive;

  testWidgets('frames', (tester) async {
    final frames = <FrameTiming>[];
    binding.addTimingsCallback(frames.addAll);

    Future<void> measure(String name, Future<void> Function() act) async {
      await Future<void>.delayed(const Duration(milliseconds: 1500));
      frames.clear();
      await act();
      await Future<void>.delayed(const Duration(milliseconds: 1200));
      _report(name, frames, binding.platformDispatcher.views.first.display.refreshRate);
    }

    final data = Platform.environment['SOTTO_DATA'];
    await tester.pumpWidget(
      SottoApp(
        back: Back(),
        open: () async => data == null ? Phone.open(channel: 'Test') : Sotto.open(dataFolder: data),
      ),
    );
    await Future<void>.delayed(const Duration(seconds: 3));

    Future<void> openTab(String name) async {
      await tester.tap(find.byWidgetPredicate((w) => w is Words && w.text == name).last);
      await Future<void>.delayed(const Duration(seconds: 1));
    }

    final home = tester.getRect(find.byType(CustomScrollView).hitTestable().first).center;
    await measure('Home', () async {
      for (final by in const [-400.0, -400.0, 400.0, 400.0]) {
        await tester.flingFrom(home - Offset(0, by / 2), Offset(0, by), 2500);
        await Future<void>.delayed(const Duration(milliseconds: 700));
      }
    });

    await openTab(Texts.navLibrary);
    final page = tester.getRect(find.byType(CustomScrollView).hitTestable().first), middle = page.center;
    await measure('slow scroll', () => tester.timedDragFrom(middle + const Offset(0, 250), const Offset(0, -500), const Duration(seconds: 2)));
    await measure('flings', () async {
      for (var i = 0; i < 12; i++) {
        await tester.flingFrom(middle + const Offset(0, 200), const Offset(0, -400), 5000);
        await Future<void>.delayed(const Duration(milliseconds: 500));
      }
    });
    await measure('same way back', () async {
      for (var i = 0; i < 12; i++) {
        await tester.flingFrom(middle - const Offset(0, 200), const Offset(0, 400), 5000);
        await Future<void>.delayed(const Duration(milliseconds: 500));
      }
    });
    await measure('open an album', () => tester.tapAt(tester.getCenter(find.byType(AlbumTile).hitTestable().first)));
    await measure('go back', () => tester.tap(find.byType(RoundButton).hitTestable().first));
    await measure('pull the bar', () async {
      final bar = Offset(page.right - 12, middle.dy);
      await tester.dragFrom(middle, const Offset(0, -60)); // it comes with the first movement
      await Future<void>.delayed(const Duration(milliseconds: 100));
      final thumb = tester.getTopLeft(
        find
            .descendant(
              of: find.byType(FastScroll).hitTestable(at: Alignment.topRight),
              matching: find.byType(Panel),
            )
            .first,
      );
      await tester.timedDragFrom(Offset(bar.dx, thumb.dy + 20), const Offset(0, 420), const Duration(seconds: 3));
    });
    await measure('sort by title', () async {
      await tester.tap(find.byType(RoundButton).hitTestable().at(tester.widgetList(find.byType(RoundButton).hitTestable()).length - 2));
      await Future<void>.delayed(const Duration(milliseconds: 600));
      await tester.tap(find.byWidgetPredicate((w) => w is Words && w.text == Texts.librarySortTitle).last);
    });
    await tester.tap(find.byWidgetPredicate((w) => w is Words && w.text == Texts.navSearch).last);
    await Future<void>.delayed(const Duration(seconds: 1));
    await measure('type in the search', () async {
      for (final text in ['m', 'mo', 'moo', 'moon', 'moon r', 'moon ri', 'moon', 'mo', 'night']) {
        await tester.enterText(find.byType(EditableText).hitTestable(), text);
        await Future<void>.delayed(const Duration(milliseconds: 180));
      }
    });
    await measure('scroll the results', () => tester.timedDragFrom(middle + const Offset(0, 250), const Offset(0, -500), const Duration(seconds: 1)));
    await measure('open the player', () => tester.tapAt(tester.getTopLeft(find.byType(MiniPlayer)) + const Offset(100, 30)));
    binding.removeTimingsCallback(frames.addAll);
  }, timeout: const Timeout(Duration(minutes: 5)));
}

void _report(String name, List<FrameTiming> frames, double rate) {
  final due = 1000 / rate;
  String of(Duration Function(FrameTiming f) part) {
    final all = [for (final f in frames) part(f).inMicroseconds / 1000]..sort();
    String at(double p) => all[((all.length - 1) * p).round()].toStringAsFixed(1);
    return '${at(.5)} / ${at(.9)} / ${at(.99)} / ${at(1)}, late ${all.where((ms) => ms > due).length}';
  }

  // ignore: avoid_print
  print(
    frames.isEmpty
        ? 'FRAMES $name: none'
        : 'FRAMES $name: ${frames.length} at ${rate.round()} Hz; ms at 50 / 90 / 99 / 100 %: build ${of((f) => f.buildDuration)}; draw ${of((f) => f.rasterDuration)}',
  );
}

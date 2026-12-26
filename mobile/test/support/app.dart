import 'dart:io';

import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/app/back.dart';
import 'package:sotto_app/music/device.dart';
import 'package:sotto_app/music/words.dart' show clock;
import 'package:sotto_app/widgets/words.dart';

import 'music.dart';
import 'server.dart';

export 'server.dart';

/// Finds a text of the app.
Finder words(String text) => find.byWidgetPredicate((w) => w is Words && w.text == text);

/// The whole app on a phone of [size], with the real library and the music of music.dart, but without sound.
final class TestApp {
  TestApp._(this.tester, this.sotto);
  final WidgetTester tester;
  final Sotto sotto;

  static final Directory _folder = () {
    final folder = Directory.systemTemp.createTempSync('sotto_app');
    makeMusic('${folder.path}/music');
    return folder;
  }();
  static int _count = 0;

  /// The music, as files.
  static String get music => '${_folder.path}/music';

  /// An empty folder for one test.
  static Directory newFolder() => Directory('${_folder.path}/folder${_count++}')..createSync();

  /// Call this in tearDownAll.
  static void clean() => _folder.deleteSync(recursive: true);

  /// [begin] prepares the library. Without it there are local files.
  static Future<TestApp> start(
    WidgetTester tester, {
    Size size = const Size(390, 844),
    String theme = 'dark',
    double textScale = 1,
    bool lessMotion = false,
    int more = 0,
    bool odd = false,
    Device device = const Device(),
    Future<void> Function(Sotto)? begin,
  }) async {
    // What is played now was played yesterday: that is the same at every hour.
    clock = () => DateTime.now().add(const Duration(days: 1));
    addTearDown(() => clock = DateTime.now);
    tester.view
      ..devicePixelRatio = 1
      ..physicalSize = size
      ..padding = const FakeViewPadding(top: 50, bottom: 22)
      ..viewPadding = const FakeViewPadding(top: 50, bottom: 22);
    tester.platformDispatcher
      ..textScaleFactorTestValue = textScale
      ..accessibilityFeaturesTestValue = FakeAccessibilityFeatures(disableAnimations: lessMotion);
    addTearDown(tester.view.reset);
    addTearDown(tester.platformDispatcher.clearAllTestValues);

    final sotto = (await tester.runAsync(() async {
      final sotto = Sotto.open(dataFolder: '${_folder.path}/data${_count++}', silent: true)..setNote('theme', theme);
      if (begin != null) {
        await begin(sotto);
        return sotto;
      }
      sotto
        ..use(SourceType.local)
        ..addFolder('${_folder.path}/music');
      if (odd) {
        makeOdd('${_folder.path}/odd');
        sotto.addFolder('${_folder.path}/odd');
      }
      if (more > 0) {
        makeMany('${_folder.path}/more', more);
        sotto.addFolder('${_folder.path}/more');
      }
      final wanted = albums.length + more + (odd ? 2 : 0);
      await happens(() => sotto.source.type == SourceType.local && !sotto.scanState.running && sotto.albums().length == wanted, what: 'The first scan');
      return sotto;
    }))!;
    await tester.pumpWidget(SottoApp(back: Back(), device: device, open: () async => sotto));
    final app = TestApp._(tester, sotto);
    await app.settle();
    return app;
  }

  /// Lets the library answer and everything that moves come to its end.
  Future<void> settle() async {
    for (var i = 0; i < 25; i++) {
      await tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 12)));
      await tester.pump(const Duration(milliseconds: 60));
    }
  }

  /// Goes on until something has happened in the app, whose clock runs faster than that of the library.
  Future<void> until(bool Function() happened, {String what = 'This'}) async {
    final late = DateTime.now().add(const Duration(seconds: 30));
    while (!happened()) {
      if (DateTime.now().isAfter(late)) throw StateError('$what did not happen');
      await settle();
    }
  }

  Future<void> tap(Finder what) async {
    await tester.tap(what);
    await settle();
  }

  /// The back button of Android.
  Future<bool> back() async {
    final did = await tester.binding.handlePopRoute();
    await settle();
    return did;
  }

  Future<void> close() async {
    await tester.pumpWidget(const SizedBox());
    await settle();
  }
}

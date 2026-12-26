// Everything that can go wrong with a server or a file while the app is used.
import 'dart:io';

import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/app/back.dart';
import 'package:sotto_app/pages/welcome_page.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/tile.dart';
import 'package:sotto_app/widgets/track_row.dart';

import 'support/app.dart';

void main() {
  late MusicServer server;
  setUp(() async => server = await MusicServer.start(TestApp.music));
  tearDown(() => server.goAway());
  tearDownAll(TestApp.clean);

  final gone = Texts.problemServerGone('Navidrome');
  final cloud = find.byWidgetPredicate((w) => w is Semantics && w.properties.label == Texts.sourceNoConnection);
  final again = words(Texts.problemTryAgain);

  /// The album at the top of the library, on a server.
  Future<TestApp> openAlbum(WidgetTester tester) async {
    final app = await TestApp.start(tester, begin: server.signIn);
    await app.tap(words('Library').last);
    await app.tap(find.byType(AlbumTile).hitTestable().first);
    return app;
  }

  /// One album in a folder of its own, whose files may be spoiled.
  Future<(TestApp, Directory)> openCopy(WidgetTester tester) async {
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
    return (app, folder);
  }

  Future<void> lose(TestApp app) async {
    await app.tester.runAsync(server.goAway);
    app.sotto.scan();
    await app.until(() => !app.sotto.source.connected, what: 'The end of the connection');
    await app.tester.pump(const Duration(seconds: 6));
    await app.settle();
  }

  double paleness(TestApp app, int row) =>
      app.tester.widget<Opacity>(find.descendant(of: find.byType(AlbumTrackRow).at(row), matching: find.byType(Opacity)).first).opacity;

  testWidgets('without a connection the app says so, and only what is here can be played', (tester) async {
    final app = await openAlbum(tester), album = app.sotto.albums().first, tracks = app.sotto.tracks(of: album);
    app.sotto.download(tracks[2], true);
    await app.until(() => app.sotto.track(tracks[2].id)!.here, what: 'The download');
    await lose(app);
    expect(paleness(app, 0), lessThan(1));
    expect(paleness(app, 2), 1);
    await expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/no-connection-390-dark.png'));

    await app.tap(find.byType(AlbumTrackRow).at(0));
    expect(words(gone), findsOneWidget);
    expect(app.sotto.player.track, 0);

    app.sotto.play(album);
    await app.until(() => app.sotto.player.track == tracks[2].id, what: 'Going on with what is here');
    expect(app.sotto.player.playing, isTrue);

    await app.back();
    expect(cloud.hitTestable(), findsOneWidget);
    await tester.runAsync(server.comeBack);
    await app.until(() => cloud.evaluate().isEmpty, what: 'The end of the cloud');
    await app.close();
  });

  testWidgets('with nothing here, playback stops where it is, and can be tried again', (tester) async {
    final app = await openAlbum(tester), album = app.sotto.albums().first;
    await lose(app);
    app.sotto.play(album);
    await app.until(() => words(gone).evaluate().isNotEmpty, what: 'The message');
    expect(app.sotto.player.playing, isFalse);
    expect(app.sotto.player.track, app.sotto.tracks(of: album).first.id, reason: 'back at what the user wanted');

    await app.until(() => words(gone).hitTestable().evaluate().isEmpty, what: 'The end of the message');
    app.sotto.setPlaying(true);
    await app.until(() => words(gone).hitTestable().evaluate().isNotEmpty, what: 'Another answer');
    await tester.runAsync(server.comeBack);
    await app.tap(again);
    await app.until(() => app.sotto.player.playing && !app.sotto.player.waiting, what: 'Playing');
    expect(app.sotto.player.track, app.sotto.tracks(of: album).first.id);
    await app.close();
  });

  testWidgets('a server that fails does not make the queue run through', (tester) async {
    final app = await openAlbum(tester), album = app.sotto.albums().first;
    server.mood = Mood.failing;
    app.sotto.play(album);
    await app.until(() => words(gone).evaluate().isNotEmpty && !app.sotto.player.playing, what: 'The message');
    expect(app.sotto.player.track, app.sotto.tracks(of: album).first.id, reason: 'back at what the user wanted');
    await app.close();
  });

  testWidgets('a server that says nothing is given up after a while', (tester) async {
    final app = await openAlbum(tester);
    server.mood = Mood.silent;
    app.sotto.play(app.sotto.albums().first);
    await app.until(() => words(gone).evaluate().isNotEmpty, what: 'The message');
    expect(app.sotto.player.playing, isFalse);
    await app.close();
  });

  testWidgets('a server that has signed the user out asks once, with the name filled in', (tester) async {
    final app = await openAlbum(tester);
    server.mood = Mood.refusing;
    app.sotto.scan();
    await app.until(() => words(Texts.problemSignInAgain('Navidrome')).evaluate().isNotEmpty, what: 'The question');
    await app.tap(words(Texts.signInSignIn));
    final fields = [for (final e in find.byType(EditableText).evaluate()) (e.widget as EditableText).controller.text];
    expect(fields, [server.address, MusicServer.user, '']);
    await app.close();
  });

  testWidgets('a file that has gone is skipped, and named', (tester) async {
    final (app, folder) = await openCopy(tester);
    File('${folder.path}/100.wav').deleteSync();
    File('${folder.path}/101.wav').writeAsStringSync('This is no music');
    app.sotto.play(app.sotto.albums().first);
    await app.until(() => words(Texts.problemFileMissing('Track 1')).evaluate().isNotEmpty || words(Texts.problemBadFile('Track 2')).evaluate().isNotEmpty);
    await app.until(() => app.sotto.player.playing && !app.sotto.player.waiting && app.sotto.track(app.sotto.player.track)!.title == 'Track 3');
    await app.close();
  });

  testWidgets('when all files have gone, the one that was pressed is named, each time', (tester) async {
    final (app, folder) = await openCopy(tester);
    for (final file in folder.listSync()) {
      file.deleteSync();
    }
    final album = app.sotto.albums().first, message = words(Texts.problemFileMissing('Track 1')).hitTestable();
    for (var time = 0; time < 2; time++) {
      time == 0 ? app.sotto.play(album) : app.sotto.setPlaying(true);
      await app.until(() => !app.sotto.player.playing && message.evaluate().isNotEmpty, what: 'The message');
      await app.until(() => message.evaluate().isEmpty, what: 'The end of the message');
      expect(app.sotto.track(app.sotto.player.track)!.title, 'Track 1');
    }
    await app.close();
  });

  testWidgets('a library that cannot be opened says so, and can be tried again', (tester) async {
    var tries = 0;
    final folder = TestApp.newFolder();
    await tester.pumpWidget(
      SottoApp(
        back: Back(),
        open: () async => tries++ == 0 ? throw const FileSystemException() : Sotto.open(dataFolder: folder.path, silent: true),
      ),
    );
    Future<void> settle() async {
      await tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 300)));
      await tester.pump(const Duration(seconds: 1));
      await tester.pump(const Duration(seconds: 1));
    }

    await settle();
    expect(tester.takeException(), isNotNull);
    expect(words(Texts.problemLibraryFailed), findsOneWidget);
    await tester.tap(again);
    await settle();
    expect(find.byType(WelcomePage), findsOneWidget);
    await tester.pumpWidget(const SizedBox());
    await settle();
  });

  testWidgets('a removed download can be taken back', (tester) async {
    final app = await openAlbum(tester), album = app.sotto.albums().first;
    app.sotto.download(album, true);
    bool all() => app.sotto.downloadState(album).done == app.sotto.downloadState(album).tracks;
    await app.until(() => app.sotto.downloadState(album).done > 0 && all(), what: 'The download');
    await app.tap(find.byWidgetPredicate((w) => w is Semantics && w.properties.label == Texts.albumMore).hitTestable());
    await app.tap(words(Texts.menuDownloaded));
    expect(all(), isFalse);
    await app.tap(words(Texts.messageUndo));
    await app.until(all, what: 'The download');
    await app.close();
  });
}

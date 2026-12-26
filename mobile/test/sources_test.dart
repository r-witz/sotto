// The first start, signing in and out, and the settings.
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto/sotto.dart' hide Format;
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/music/device.dart';
import 'package:sotto_app/music/folder.dart';
import 'package:sotto_app/pages/welcome_page.dart';
import 'package:sotto_app/settings/equaliser.dart';
import 'package:sotto_app/shared/format.dart';
import 'package:sotto_app/shared/texts.dart';
import 'package:sotto_app/widgets/buttons.dart';
import 'package:sotto_app/widgets/toggle.dart';

import 'support/app.dart';

/// A phone whose picker gives one folder, or none.
class _Phone extends Device {
  const _Phone(this.folder);
  final String? folder;
  @override
  Future<String?> pickFolder() async => folder;
}

/// A phone that does not let the app have a folder.
class _Closed extends Device {
  const _Closed();
  @override
  Future<String?> pickFolder() async => throw PlatformException(code: 'denied');
}

/// An Android phone. Its music lies in [folder], and it lets the app read it if [allows] says so.
class _Android extends _Phone {
  _Android(super.folder, {this.allows = true});
  bool allows;
  @override
  bool get hasAllMusic => true;
  @override
  Future<String?> askForAllMusic() async => allows ? Folder.everything : null;
}

void main() {
  late MusicServer server;
  setUpAll(() async => server = await MusicServer.start(TestApp.music));
  setUp(() => server.mood = Mood.well);
  tearDownAll(() async {
    await server.goAway();
    TestApp.clean();
  });

  Future<void> nothing(Sotto _) async {}
  Finder label(String text) => find.byWidgetPredicate((w) => w is Semantics && w.properties.label == text);
  Finder button(String text) => find.byWidgetPredicate((w) => w is SolidButton && w.text == text);
  final signIn = button(Texts.signInSignIn).last; // the one of the dialog, above that of the first page
  Future<void> openSettings(TestApp app) => app.tap(label(Texts.navSettings).hitTestable());

  group('the first start', () {
    testWidgets('a folder is chosen, and the music is there', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, device: _Phone(TestApp.music));
      expect(find.byType(WelcomePage), findsOneWidget);
      await app.tap(button(Texts.welcomeChooseFolder));
      await app.until(() => find.byType(WelcomePage).evaluate().isEmpty && words('First Light').evaluate().isNotEmpty, what: 'Home');
      await app.close();
    });

    testWidgets('no folder is chosen, and nothing changes', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, device: const _Phone(null));
      await app.tap(button(Texts.welcomeChooseFolder));
      expect(find.byType(WelcomePage), findsOneWidget);
      expect(app.sotto.source.type, SourceType.none);
      await app.close();
    });

    testWidgets('a phone that gives no access is no dead end', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, device: const _Closed());
      await app.tap(button(Texts.welcomeChooseFolder));
      expect(words(Texts.problemFolderNotAllowed), findsOneWidget);
      await app.close();
    });

    testWidgets('a phone with a way to all music offers it first, and says where a refusal can be changed', (tester) async {
      final phone = _Android(TestApp.music, allows: false);
      final app = await TestApp.start(tester, begin: nothing, device: phone, theme: 'light', size: const Size(360, 740));
      await expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/welcome-all-music-360-light.png'));
      await app.tap(button(Texts.folderAllMusic));
      expect(words(Texts.folderAllowInSettings), findsOneWidget);
      expect(find.byType(WelcomePage), findsOneWidget);
      await app.until(() => words(Texts.folderAllowInSettings).hitTestable().evaluate().isEmpty, what: 'The end of the message');
      phone.allows = true;
      await app.tap(button(Texts.folderAllMusic));
      await app.until(() => find.byType(WelcomePage).evaluate().isEmpty, what: 'Home');
      expect(app.sotto.folders, [Folder.everything]);
      await app.close();
    });

    testWidgets('all music takes the place of folders, and a folder that of all music', (tester) async {
      final app = await TestApp.start(tester, device: _Android(TestApp.music));
      await openSettings(app);
      await tester.ensureVisible(words(Texts.folderAllMusic));
      await app.settle();
      await app.tap(words(Texts.folderAllMusic));
      expect(app.sotto.folders, [Folder.everything]);
      expect(words(Texts.folderAdd), findsNothing);
      await app.close();
    });

    testWidgets('an empty folder is said to be empty', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, device: _Phone(TestApp.newFolder().path));
      await app.tap(button(Texts.welcomeChooseFolder));
      await app.until(() => words(Texts.scanNothingFound).evaluate().isNotEmpty, what: 'The page without music');
      await app.close();
    });
  });

  group('signing in', () {
    Future<TestApp> openForm(WidgetTester tester) async {
      final app = await TestApp.start(tester, begin: nothing);
      await app.tap(words('Navidrome'));
      await app.tap(button(Texts.welcomeSignIn));
      return app;
    }

    Future<void> fill(WidgetTester tester, List<String> texts) async {
      for (final (i, text) in texts.indexed) {
        await tester.enterText(find.byType(EditableText).at(i), text);
      }
    }

    testWidgets('works, and shows the music', (tester) async {
      final app = await openForm(tester);
      await fill(tester, [server.address, MusicServer.user, MusicServer.password]);
      await app.tap(signIn);
      await app.until(() => words('First Light').evaluate().isNotEmpty, what: 'Home');
      expect(tester.testTextInput.isVisible, isFalse);
      await app.close();
    });

    testWidgets('asks for the address first', (tester) async {
      final app = await openForm(tester);
      await app.tap(signIn);
      expect(words(Texts.signInMissingAddress), findsOneWidget);
      await app.close();
    });

    testWidgets('tells a wrong password, and lets it be corrected', (tester) async {
      server.mood = Mood.refusing;
      final app = await openForm(tester);
      await fill(tester, [server.address, MusicServer.user, 'wrong']);
      await app.tap(signIn);
      await app.until(() => words(Texts.problemWrongPassword).evaluate().isNotEmpty, what: 'The message');
      expect(tester.widget<EditableText>(find.byType(EditableText).at(2)).focusNode.hasFocus, isTrue);
      await tester.enterText(find.byType(EditableText).at(2), 'w');
      await app.settle();
      expect(words(Texts.problemWrongPassword), findsNothing, reason: 'it goes when something is typed');
      await app.close();
    });

    testWidgets('tells a server that nobody answers for', (tester) async {
      final app = await openForm(tester);
      await fill(tester, ['http://127.0.0.1:9', MusicServer.user, MusicServer.password]);
      await app.tap(signIn);
      await app.until(() => words(Texts.problemServerGone('Navidrome')).evaluate().isNotEmpty, what: 'The message');
      await app.close();
    });

    testWidgets('can be cancelled while the server says nothing', (tester) async {
      server.mood = Mood.silent;
      final app = await openForm(tester);
      await fill(tester, [server.address, MusicServer.user, MusicServer.password]);
      await app.tap(signIn);
      expect(app.sotto.signInState.running, isTrue);
      expect(await app.back(), isTrue);
      expect(app.sotto.signInState.running, isFalse);
      expect(find.byType(WelcomePage).hitTestable(), findsOneWidget);
      expect(tester.testTextInput.isVisible, isFalse);
      await app.close();
    });

    testWidgets('the button stays above the keyboard on a small phone', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, size: const Size(360, 740));
      await app.tap(words('Jellyfin'));
      await app.tap(button(Texts.welcomeSignIn));
      tester.view.viewInsets = const FakeViewPadding(bottom: 300);
      await app.settle();
      expect(tester.getRect(signIn).bottom, lessThanOrEqualTo(740 - 300));
      await app.close();
    });
  });

  group('settings', () {
    testWidgets('signing out asks first, and then begins again', (tester) async {
      final app = await TestApp.start(tester, begin: server.signIn);
      await openSettings(app);
      await app.tap(words(Texts.signInSignOut));
      await app.tap(button(Texts.signInCancel));
      expect(app.sotto.source.type, SourceType.navidrome);
      await app.tap(words(Texts.signInSignOut));
      await app.tap(button(Texts.signInSignOut));
      await app.until(() => find.byType(WelcomePage).evaluate().isNotEmpty, what: 'The first page');
      await app.close();
    });

    testWidgets('the equaliser follows one finger, and says where a band ends', (tester) async {
      final app = await TestApp.start(tester, begin: server.signIn);
      await openSettings(app);
      await app.tap(words(Texts.settingsSound).hitTestable());
      final low = label(Texts.equaliserBand('31')), high = label(Texts.equaliserBandThousand(16));
      await tester.ensureVisible(low);
      await app.settle();
      final first = await tester.startGesture(tester.getCenter(low), pointer: 1), second = await tester.startGesture(tester.getCenter(high), pointer: 2);
      await first.moveBy(const Offset(0, -300));
      await second.moveBy(const Offset(0, 20));
      await first.up();
      await second.moveBy(const Offset(0, 20));
      await second.up();
      await app.settle();
      expect(gainsOf(app.sotto), [12, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
      final knob = tester.widget<Semantics>(low).properties;
      expect((knob.increasedValue, knob.onIncrease, knob.decreasedValue), (null, null, Format.decibels(11)));
      await app.close();
    });

    testWidgets('the sound is as it is set', (tester) async {
      final app = await TestApp.start(tester, begin: server.signIn);
      await openSettings(app);
      await app.tap(words(Texts.settingsSound).hitTestable());
      expect(words(Texts.settingsPlayOn), findsNothing, reason: 'one output is no choice');
      await app.tap(words(Texts.settingsQualitySmall).last);
      expect((app.sotto.sound.quality, app.sotto.sound.qualityMobile), (0, 128));
      await app.tap(words(Texts.equaliserBass));
      expect(app.sotto.equaliser.first, greaterThan(0));
      await tester.ensureVisible(find.byType(Toggle).last);
      await app.settle();
      final same = app.sotto.sound.sameVolume;
      await app.tap(find.byType(Toggle).last);
      expect(app.sotto.sound.sameVolume, !same);
      await app.tap(words(Texts.settingsCrossfadeSeconds(6)));
      expect(app.sotto.sound.crossfade, const Duration(seconds: 6));
      expect(tester.binding.hasScheduledFrame, isFalse);
      await app.close();
    });

    testWidgets('a field that is left takes the keyboard with it', (tester) async {
      final app = await TestApp.start(tester);
      await app.tap(words('Search').last);
      await tester.tap(find.byType(EditableText));
      await app.settle();
      expect(tester.testTextInput.isVisible, isTrue);
      await app.tap(words('Home').last);
      expect(tester.testTextInput.isVisible, isFalse);
      await openSettings(app);
      expect(tester.testTextInput.isVisible, isFalse);
      await app.close();
    });

    testWidgets('everything is named and large enough', (tester) async {
      final reader = tester.ensureSemantics(), app = await TestApp.start(tester, begin: server.signIn);
      await openSettings(app);
      await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      for (final part in [Texts.settingsSound, Texts.settingsLook]) {
        await app.tap(words(part).hitTestable());
        await expectLater(tester, meetsGuideline(labeledTapTargetGuideline));
      }
      reader.dispose();
      await app.close();
    });
  });

  // Compared with the pictures in goldens/. After a wanted change: flutter test --update-goldens test/sources_test.dart, then look at them.
  const large = Size(390, 844), small = Size(360, 740);
  for (final (size, theme, textScale) in const [(large, 'dark', 1.0), (large, 'light', 1.0), (small, 'dark', 1.0), (small, 'light', 2.0)]) {
    final wide = size.width.round(), name = textScale == 1 ? '$wide-$theme' : '$wide-$theme-large-text';
    Future<void> look(String page) => expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/$page-$name.png'));

    testWidgets('looks: the first start, $name', (tester) async {
      final app = await TestApp.start(tester, begin: nothing, size: size, theme: theme, textScale: textScale);
      await look('welcome');
      await tester.ensureVisible(words('Jellyfin'));
      await app.settle();
      await app.tap(words('Jellyfin'));
      await tester.ensureVisible(button(Texts.welcomeSignIn));
      await app.settle();
      await app.tap(button(Texts.welcomeSignIn));
      FocusManager.instance.primaryFocus!.unfocus(); // the cursor blinks
      await app.settle();
      await look('sign-in');
      await app.close();
    });

    testWidgets('looks: the settings, $name', (tester) async {
      // Without a folder or a server, whose addresses are others each time.
      final app = await TestApp.start(tester, begin: (sotto) async => sotto.use(SourceType.local), size: size, theme: theme, textScale: textScale);
      await openSettings(app);
      await look('settings-music');
      await app.tap(words(Texts.settingsSound).hitTestable());
      await look('settings-sound');
      await app.tap(words(Texts.settingsLook).hitTestable());
      await look('settings-look');
      await app.close();
    });
  }
}

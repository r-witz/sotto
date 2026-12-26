// Compares the screens with the pictures in goldens/. After a wanted change: flutter test --update-goldens test/screens_test.dart, then look at them.
import 'package:flutter/widgets.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:sotto_app/app/app.dart';
import 'package:sotto_app/player/mini_player.dart';
import 'package:sotto_app/widgets/buttons.dart';
import 'package:sotto_app/widgets/tile.dart';

import 'support/app.dart';

void main() {
  tearDownAll(TestApp.clean);

  const large = Size(390, 844), small = Size(360, 740);
  for (final (size, theme, textScale) in const [
    (large, 'dark', 1.0),
    (large, 'light', 1.0),
    (small, 'dark', 1.0),
    (small, 'light', 1.0),
    (small, 'dark', 2.0),
  ]) {
    final wide = size.width.round(), name = textScale == 1 ? '$wide-$theme' : '$wide-$theme-large-text';
    testWidgets(name, (tester) async {
      final app = await TestApp.start(tester, size: size, theme: theme, textScale: textScale);
      Future<void> look(String page) => expectLater(find.byType(SottoApp), matchesGoldenFile('goldens/$page-$name.png'));

      await look('home');
      await app.tap(words('Library').last);
      await look('library');
      await app.tap(find.byType(AlbumTile).hitTestable().first);
      app.sotto.play(app.sotto.albums().first, start: 1);
      app.sotto.setPlaying(false);
      await app.settle();
      await look('album');
      await app.tap(find.byType(RoundButton).hitTestable().last);
      await look('menu');
      await app.back();
      await app.tap(find.byType(MiniPlayer));
      await look('now');
      await app.close();
    });
  }
}

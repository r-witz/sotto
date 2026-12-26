import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart' show Phone, SourceType;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/words.dart';

/// The first start: where is the music?
class WelcomePage extends StatelessWidget {
  const WelcomePage({super.key});

  Future<void> _choose(BuildContext context) async {
    final sotto = Music.of(context).sotto, folder = await Phone.pickFolder();
    if (folder == null) return;
    sotto
      ..use(SourceType.local)
      ..addFolder(folder);
  }

  @override
  Widget build(BuildContext context) => Padding(
    padding: MediaQuery.paddingOf(context) + EdgeInsets.symmetric(horizontal: sizes.pageMargin),
    child: Column(
      mainAxisAlignment: MainAxisAlignment.center,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Semantics(header: true, child: Words(Texts.welcomeTitle, types.welcomeTitle, color: context.palette.text)),
        const SizedBox(height: 28),
        MainButton(icon: SottoIcons.folder, text: Texts.welcomeChooseFolder, onTap: () => _choose(context)),
      ],
    ),
  );
}

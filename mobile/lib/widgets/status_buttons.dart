import 'package:flutter/widgets.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import 'buttons.dart';
import 'glyph.dart';

/// Opens the settings, from the head of the first page of a tab.
class SettingsButton extends StatelessWidget {
  const SettingsButton({super.key});
  @override
  Widget build(BuildContext context) =>
      RoundButton.quiet(SottoIcons.settings, label: Texts.navSettings, onTap: () => Nav.of(context).open(const SettingsPlace()));
}

/// The crossed cloud in the head of a page, while the server cannot be reached. It opens the settings of the server.
class AwayButton extends StatelessWidget {
  const AwayButton({super.key});
  @override
  Widget build(BuildContext context) => ValueListenableBuilder(
    valueListenable: Music.of(context).away,
    builder: (context, away, _) => AnimatedSwitcher(
      duration: Motion.fadeOf(context, Times.toastFade),
      child: away
          ? RoundButton.quiet(SottoIcons.cloudOff, label: Texts.sourceNoConnection, onTap: () => Nav.of(context).open(const SettingsPlace()))
          : const SizedBox(),
    ),
  );
}

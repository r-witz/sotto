import 'package:flutter/widgets.dart';

import '../app/place.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../pages/page_frame.dart';
import '../shared/texts.dart';
import '../widgets/chips.dart';
import '../widgets/heading.dart';
import '../widgets/words.dart';
import 'look_part.dart';
import 'music_part.dart';
import 'sound_part.dart';

/// The settings, in three parts.
class SettingsPage extends StatefulWidget {
  const SettingsPage(this.part, {super.key});
  final SettingsPart part;
  @override
  State<SettingsPage> createState() => _SettingsPageState();
}

class _SettingsPageState extends State<SettingsPage> {
  late SettingsPart _part = widget.part;

  @override
  Widget build(BuildContext context) => PageFrame(
    title: Texts.settingsTitle,
    titleLeaves: 44,
    slivers: [
      SliverToBoxAdapter(
        child: Padding(
          padding: EdgeInsets.fromLTRB(sizes.pageMargin, PageFrame.bar + 15, sizes.pageMargin, 15),
          child: Heading(1, child: Words(Texts.settingsTitle, types.pageTitle, color: context.palette.text)),
        ),
      ),
      SliverToBoxAdapter(
        child: Chips(
          names: const [Texts.settingsMusic, Texts.settingsSound, Texts.settingsLook],
          chosen: _part.index,
          onChoose: (i) => setState(() => _part = SettingsPart.values[i]),
        ),
      ),
      SliverPadding(
        padding: EdgeInsets.fromLTRB(sizes.pageMargin, 18, sizes.pageMargin, 0),
        sliver: SliverToBoxAdapter(
          child: switch (_part) {
            SettingsPart.music => const MusicPart(),
            SettingsPart.sound => const SoundPart(),
            SettingsPart.look => const LookPart(),
          },
        ),
      ),
    ],
  );
}

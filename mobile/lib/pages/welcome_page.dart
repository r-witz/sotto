import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SourceType;

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/sources.dart';
import '../shared/texts.dart';
import '../sign_in/add_folder.dart';
import '../sign_in/sign_in.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/layers.dart';
import '../widgets/press.dart';
import '../widgets/rows.dart';
import '../widgets/source_icon.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';
import '../widgets/heading.dart';

/// The first start: where is the music?
class WelcomePage extends StatelessWidget {
  const WelcomePage({super.key});

  @override
  Widget build(BuildContext context) => const Toasts(child: Layers(child: _Welcome()));
}

class _Welcome extends StatefulWidget {
  const _Welcome();
  @override
  State<_Welcome> createState() => _WelcomeState();
}

class _WelcomeState extends State<_Welcome> {
  SourceType _chosen = SourceType.local;

  Future<void> _go() async {
    if (_chosen != SourceType.local) return showSignIn(context, _chosen);
    final sotto = Music.of(context).sotto;
    if (await chooseFolder(context)) sotto.use(SourceType.local);
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return SingleChildScrollView(
      padding: MediaQuery.paddingOf(context) + EdgeInsets.fromLTRB(sizes.pageMargin, 68, sizes.pageMargin, 30),
      child: Column(
        children: [
          Semantics(
            label: Texts.appName,
            child: Glyph(SottoIcons.wordmark, size: 34, color: palette.text),
          ),
          const SizedBox(height: 20),
          Heading(
            1,
            child: Words(Texts.welcomeTitle, types.welcomeTitle, color: palette.text, align: TextAlign.center),
          ),
          const SizedBox(height: 26),
          Panel(
            color: palette.card,
            radius: BorderRadius.circular(sizes.cardRadius),
            shadows: palette.shadowCard,
            child: Padding(
              padding: const EdgeInsets.all(6),
              child: Column(
                children: [for (final type in allSources) _SourceRow(type: type, chosen: type == _chosen, onTap: () => setState(() => _chosen = type))],
              ),
            ),
          ),
          const SizedBox(height: 20),
          SizedBox(
            width: double.infinity,
            child: SolidButton(_chosen == SourceType.local ? Texts.welcomeChooseFolder : Texts.welcomeSignIn, onTap: _go),
          ),
        ],
      ),
    );
  }
}

class _SourceRow extends StatelessWidget {
  const _SourceRow({required this.type, required this.chosen, required this.onTap});
  final SourceType type;
  final bool chosen;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, radius = BorderRadius.circular(18);
    return Press(
      onTap: onTap,
      selected: chosen,
      radius: radius,
      child: DecoratedBox(
        decoration: BoxDecoration(color: chosen ? palette.fill : null, borderRadius: radius),
        child: ConstrainedBox(
          constraints: const BoxConstraints(minHeight: 58),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 7),
            child: Row(
              spacing: 14,
              children: [
                IconTile.small(type.icon),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Words(type.title, types.sourceRow, color: palette.text),
                      Words(type == SourceType.local ? Texts.outputThisPhone : Texts.sourceYourOwnServer, types.sourceDetail, color: palette.text2),
                    ],
                  ),
                ),
                RadioMark(on: chosen),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

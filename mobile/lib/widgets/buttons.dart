import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import 'glyph.dart';
import 'press.dart';
import 'words.dart';

/// An icon on its own, with room for a finger around it.
class IconPress extends StatelessWidget {
  const IconPress(
    this.icon, {
    required this.label,
    required this.onTap,
    this.on = false,
    this.size = 44,
    this.iconSize = 22,
    this.color,
    this.toggles = false,
    super.key,
  });
  final IconShape icon;
  final String label;
  final VoidCallback? onTap;

  /// Whether what it switches is on. It then has the accent colour.
  final bool on;

  /// Whether it switches something, for screen readers.
  final bool toggles;
  final double size, iconSize;
  final Color? color;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: label,
    toggled: toggles ? on : null,
    shrink: .92,
    radius: Panel.round,
    child: SizedBox.square(
      dimension: size,
      child: Center(
        child: Opacity(
          opacity: onTap == null ? Effects.offOpacity : 1,
          child: Glyph(icon, size: iconSize, color: on ? context.accent.line : color ?? context.palette.text2),
        ),
      ),
    ),
  );
}

/// A round button of light glass that lies on the backdrop.
class RoundButton extends StatelessWidget {
  const RoundButton(this.icon, {required this.label, required this.onTap, this.size = 42, super.key}) : quiet = false, on = false;

  /// For the head of a page, beside its title or a field. It has the accent colour while what it stands for is [on].
  const RoundButton.quiet(this.icon, {required this.label, required this.onTap, this.size = 42, this.on = false, super.key}) : quiet = true;
  final IconShape icon;
  final String label;
  final VoidCallback? onTap;
  final double size;
  final bool quiet, on;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: label,
    shrink: .92,
    radius: Panel.round,
    child: Opacity(
      opacity: onTap == null ? Effects.offOpacity : 1,
      child: Panel(
        color: on ? context.accent.fill : (quiet ? context.palette.card : context.palette.round),
        radius: Panel.round,
        shadows: on ? const [] : (quiet ? context.palette.shadowCard : context.palette.shadowRound),
        child: SizedBox.square(
          dimension: size,
          child: Center(child: Glyph(icon, size: 22, color: on ? context.accent.onFill : (quiet ? context.palette.text2 : context.palette.text))),
        ),
      ),
    ),
  );
}

/// Ends something, like changing the home page. It lies above the page.
class DoneButton extends StatelessWidget {
  const DoneButton({required this.text, required this.onTap, super.key});
  final String text;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: text,
    shrink: Effects.buttonPressScale,
    radius: Panel.round,
    child: Panel(
      color: context.accent.fill,
      radius: Panel.round,
      shadows: context.palette.shadowDone,
      child: ConstrainedBox(
        constraints: BoxConstraints(minHeight: sizes.doneHeight),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 20),
          child: Center(widthFactor: 1, heightFactor: 1, child: Words(text, types.done, color: context.accent.onFill)),
        ),
      ),
    ),
  );
}

/// A word to press in the head of a section.
class TextPress extends StatelessWidget {
  const TextPress(this.text, {required this.label, required this.onTap, super.key});
  final String text, label;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: label,
    child: Padding(
      padding: const EdgeInsets.symmetric(vertical: 8),
      child: Words(text, types.textButton, color: context.palette.text2),
    ),
  );
}

/// The one button of a page that has the accent colour.
class MainButton extends StatelessWidget {
  const MainButton({required this.icon, required this.text, required this.onTap, super.key});
  final IconShape icon;
  final String text;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final accent = context.accent;
    return Press(
      onTap: onTap,
      label: text,
      shrink: .98,
      radius: Panel.round,
      child: Opacity(
        opacity: onTap == null ? Effects.offOpacity : 1,
        child: Panel(
          color: accent.fill,
          radius: Panel.round,
          shadows: context.palette.shadowMainButton,
          child: ConstrainedBox(
            constraints: BoxConstraints(minHeight: sizes.mainButtonHeight),
            child: Padding(
              padding: const EdgeInsets.only(left: 24, right: 28),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                spacing: 9,
                children: [
                  Glyph(icon, size: 20, color: accent.onFill),
                  Words(text, types.mainButton, color: accent.onFill),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// The large round play button of the full player.
class PlayButton extends StatelessWidget {
  const PlayButton({required this.icon, required this.label, required this.onTap, super.key});
  final IconShape icon;
  final String label;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: label,
    shrink: .95,
    radius: Panel.round,
    child: Panel(
      color: context.accent.fill,
      radius: Panel.round,
      shadows: context.palette.shadowPlayNow,
      child: SizedBox.square(
        dimension: sizes.nowPlay,
        child: Center(
          child: Glyph(icon, size: sizes.nowPlayIcon, color: context.accent.onFill),
        ),
      ),
    ),
  );
}

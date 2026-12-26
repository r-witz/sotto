import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import 'press.dart';

/// A switch. It has no text of its own: [label] says what it switches.
class Toggle extends StatelessWidget {
  const Toggle({required this.on, required this.label, required this.onChanged, this.actions = const {}, super.key});
  final bool on;
  final String label;
  final ValueChanged<bool>? onChanged;

  /// What else a screen reader offers here.
  final Map<CustomSemanticsAction, VoidCallback> actions;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, time = Motion.of(context, Times.toastFade), size = Size(sizes.switchWidth, sizes.switchHeight);
    return Press(
      onTap: onChanged == null
          ? null
          : () {
              HapticFeedback.selectionClick();
              onChanged!(!on);
            },
      label: label,
      toggled: on,
      actions: actions,
      radius: Panel.round,
      child: Padding(
        padding: EdgeInsets.symmetric(vertical: (sizes.iconButton - size.height) / 2),
        child: AnimatedContainer(
          duration: time,
          width: size.width,
          height: size.height,
          padding: EdgeInsets.all(sizes.switchPadding),
          decoration: BoxDecoration(color: on ? context.accent.line : palette.track, borderRadius: Panel.round),
          child: AnimatedAlign(
            alignment: on ? Alignment.centerRight : Alignment.centerLeft,
            duration: time,
            curve: Motion.ease,
            child: Panel(
              color: on ? (palette.isLight ? palette.switchKnobOff : palette.switchKnob) : palette.switchKnobOff,
              radius: Panel.round,
              shadows: palette.shadowSwitchKnob,
              child: SizedBox.square(dimension: sizes.switchKnobSize),
            ),
          ),
        ),
      ),
    );
  }
}

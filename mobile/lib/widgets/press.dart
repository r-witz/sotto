import 'package:flutter/semantics.dart' show CustomSemanticsAction, SemanticsRole;
import 'package:flutter/services.dart' show LogicalKeyboardKey;
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';

/// Something to press. It reacts in the next frame, not after Flutter has decided whether the finger is scrolling.
///
/// What it does for a screen reader and for a keyboard is the same for every button of the app, so all of them are built on this.
class Press extends StatefulWidget {
  const Press({
    required this.child,
    required this.onTap,
    this.onLongPress,
    this.label,
    this.hint,
    this.selected,
    this.toggled,
    this.checked,
    this.role = SemanticsRole.none,
    this.actions = const {},
    this.keys = const {},
    this.shrink = 1,
    this.highlight,
    this.radius = BorderRadius.zero,
    super.key,
  });

  final Widget child;

  /// null: it cannot be pressed now.
  final VoidCallback? onTap;
  final VoidCallback? onLongPress;

  /// What a screen reader says instead of the texts inside.
  final String? label;
  final String? hint;
  final bool? selected, toggled, checked;
  final SemanticsRole role;

  /// What else a screen reader offers here, for what others do by dragging.
  final Map<CustomSemanticsAction, VoidCallback> actions;

  /// What some keys do while it has the focus. The menu key, or Shift and F10, always do the same as a long press.
  final Map<ShortcutActivator, VoidCallback> keys;

  /// Its size while it is held down.
  final double shrink;

  /// A colour behind it while it is held down.
  final Color? highlight;
  final BorderRadius radius;

  @override
  State<Press> createState() => _PressState();
}

class _PressState extends State<Press> {
  bool _down = false, _focused = false;
  Offset _from = Offset.zero;

  void _set(bool down) {
    if (_down != down) setState(() => _down = down);
  }

  @override
  Widget build(BuildContext context) {
    final on = widget.onTap != null || widget.onLongPress != null;
    var child = widget.child;
    if (widget.highlight case final colour?) {
      child = DecoratedBox(
        decoration: BoxDecoration(color: _down ? colour : const Color(0x00000000), borderRadius: widget.radius),
        child: child,
      );
    }
    child = CustomPaint(foregroundPainter: _focused ? _Ring(widget.radius, context.palette.text) : null, child: child);
    if (widget.shrink != 1) child = AnimatedScale(scale: _down ? widget.shrink : 1, duration: Motion.of(context, Times.press), child: child);
    return Semantics(
      container: true,
      button: true,
      enabled: on,
      label: widget.label,
      hint: widget.hint,
      selected: widget.selected,
      toggled: widget.toggled,
      checked: widget.checked,
      role: widget.role,
      customSemanticsActions: widget.actions,
      onTap: widget.onTap,
      onLongPress: widget.onLongPress,
      child: ExcludeSemantics(
        excluding: widget.label != null,
        child: CallbackShortcuts(
          bindings: {
            ...widget.keys,
            if (widget.onLongPress case final menu?) ...{
              const SingleActivator(LogicalKeyboardKey.contextMenu): menu,
              const SingleActivator(LogicalKeyboardKey.f10, shift: true): menu,
            },
          },
          child: FocusableActionDetector(
            enabled: on,
            onShowFocusHighlight: (focused) => setState(() => _focused = focused),
            actions: {
              ActivateIntent: CallbackAction<ActivateIntent>(
                onInvoke: (_) {
                  widget.onTap?.call();
                  return null;
                },
              ),
            },
            child: Listener(
              onPointerDown: on
                  ? (e) {
                      _from = e.position;
                      _set(true);
                    }
                  : null,
              onPointerMove: (e) {
                if (_down && (e.position - _from).distance > 10) _set(false);
              },
              onPointerUp: (_) => _set(false),
              onPointerCancel: (_) => _set(false),
              child: GestureDetector(
                behavior: HitTestBehavior.opaque,
                excludeFromSemantics: true,
                onTap: widget.onTap,
                onLongPress: widget.onLongPress,
                child: child,
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// Shows where the focus of the keyboard is. The gap makes it visible around something of the same colour, too.
class _Ring extends CustomPainter {
  const _Ring(this.radius, this.color);
  final BorderRadius radius;
  final Color color;

  @override
  void paint(Canvas canvas, Size size) => canvas.drawRRect(
    radius.toRRect(Offset.zero & size).inflate(sizes.focusOffset + sizes.focusWidth / 2),
    Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = sizes.focusWidth
      ..color = color,
  );

  @override
  bool shouldRepaint(_Ring old) => old.radius != radius || old.color != color;
}

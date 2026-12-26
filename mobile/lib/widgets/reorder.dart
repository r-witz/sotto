import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../shared/texts.dart';
import 'glyph.dart';

/// Rows of the same height that are put in order by their handles, for a scroll view.
class ReorderList extends StatelessWidget {
  const ReorderList({
    required this.count,
    required this.extent,
    required this.keyOf,
    required this.onMove,
    required this.row,
    this.radius = 14,
    this.padding = 0,
    super.key,
  });
  final int count;

  /// The height of a row.
  final double extent;

  /// Stays with a row while others move.
  final Key Function(int index) keyOf;

  /// [to] is the index afterwards.
  final void Function(int from, int to) onMove;
  final Widget Function(BuildContext context, int index) row;

  /// The corners of a row that is held up, and the room beside it.
  final double radius, padding;

  @override
  Widget build(BuildContext context) => SliverReorderableList(
    itemExtent: extent,
    itemCount: count,
    onReorderItem: (from, to) {
      if (from == to) return;
      HapticFeedback.lightImpact();
      onMove(from, to);
    },
    onReorderStart: (_) => HapticFeedback.selectionClick(),
    proxyDecorator: (child, _, _) => Stack(
      fit: StackFit.passthrough,
      children: [
        Positioned.fill(
          left: padding,
          right: padding,
          child: Panel(color: context.palette.raise, radius: BorderRadius.circular(radius), shadows: context.palette.shadowMenu),
        ),
        child,
      ],
    ),
    itemBuilder: (context, i) => KeyedSubtree(key: keyOf(i), child: row(context, i)),
  );
}

/// The handle of a row in a [ReorderList]. With a keyboard the arrow keys move the row, and a screen reader uses [moves] on the row itself.
class ReorderHandle extends StatefulWidget {
  const ReorderHandle({required this.index, required this.count, required this.label, required this.onMove, this.width = 40, super.key});
  final int index, count;

  /// What the handle is for, shown to nobody but named for tests and tools.
  final String label;
  final void Function(int from, int to) onMove;
  final double width;

  @override
  State<ReorderHandle> createState() => _ReorderHandleState();
}

class _ReorderHandleState extends State<ReorderHandle> {
  bool _focused = false;

  KeyEventResult _key(FocusNode _, KeyEvent key) {
    if (key is KeyUpEvent) return KeyEventResult.ignored;
    final to = switch (key.logicalKey) {
      LogicalKeyboardKey.arrowUp => widget.index - 1,
      LogicalKeyboardKey.arrowDown => widget.index + 1,
      _ => null,
    };
    if (to == null) return KeyEventResult.ignored;
    if (to >= 0 && to < widget.count) widget.onMove(widget.index, to);
    return KeyEventResult.handled;
  }

  @override
  Widget build(BuildContext context) => ExcludeSemantics(
    child: Focus(
      onKeyEvent: _key,
      debugLabel: widget.label,
      onFocusChange: (focused) => setState(() => _focused = focused),
      child: ReorderableDragStartListener(
        index: widget.index,
        child: SizedBox(
          width: widget.width,
          height: 44,
          child: DecoratedBox(
            decoration: _focused && FocusManager.instance.highlightMode == FocusHighlightMode.traditional
                ? BoxDecoration(
                    border: Border.all(color: context.palette.text, width: sizes.focusWidth),
                    borderRadius: BorderRadius.circular(sizes.focusRadius),
                  )
                : const BoxDecoration(),
            child: Center(child: Glyph(SottoIcons.grip, size: 20, color: context.palette.text3)),
          ),
        ),
      ),
    ),
  );
}

/// What a screen reader offers on a row, because dragging needs eyes.
Map<CustomSemanticsAction, VoidCallback> moves(int index, int count, void Function(int from, int to) onMove) => {
  if (index > 0) const CustomSemanticsAction(label: Texts.menuMoveUp): () => onMove(index, index - 1),
  if (index < count - 1) const CustomSemanticsAction(label: Texts.menuMoveDown): () => onMove(index, index + 1),
};

/// Lets the rows below one that was removed move up into its place.
final class Gap {
  Gap(TickerProvider ticker) : _open = AnimationController(vsync: ticker);
  final AnimationController _open;
  int _at = 0;

  /// The row [index] has gone.
  void close(BuildContext context, int index) {
    _at = index;
    _open.value = 1;
    _open.animateTo(0, duration: Motion.of(context, Times.reorder), curve: Motion.ease);
  }

  Widget around({required int index, required double extent, required Widget child}) => AnimatedBuilder(
    animation: _open,
    builder: (context, child) => Transform.translate(offset: Offset(0, index >= _at ? _open.value * extent : 0), child: child),
    child: child,
  );

  void dispose() => _open.dispose();
}

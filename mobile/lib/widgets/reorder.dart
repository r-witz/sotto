import 'dart:math' show max, min;

import 'package:flutter/gestures.dart' show Drag;
import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../shared/texts.dart';
import 'glyph.dart';
import 'one_stop.dart';
import 'held_row.dart';

/// Rows of the same height that are put in order by their handles, for a scroll view.
class ReorderList extends StatefulWidget {
  const ReorderList({
    required this.count,
    required this.extent,
    required this.keyOf,
    required this.onMove,
    required this.row,
    this.onRemove,
    this.radius = 14,
    this.padding = 0,
    this.covered = EdgeInsets.zero,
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

  /// What the key Delete does.
  final ValueChanged<int>? onRemove;

  /// The corners of a row that is held up, and the room beside it.
  final double radius, padding;

  /// What other things lie over the scroll view, such as the small player.
  final EdgeInsets covered;

  @override
  State<ReorderList> createState() => _ReorderListState();
}

class _ReorderListState extends State<ReorderList> {
  /// The row whose handle takes the focus when it is built, after a key moved or removed one. Flutter builds every row anew whose place changed.
  int? _next;

  void _move(int from, int to) {
    if (to < 0 || to >= widget.count) return;
    _next = to;
    widget.onMove(from, to);
  }

  void _remove(int index) {
    _next = min(index, widget.count - 2);
    widget.onRemove!(index);
  }

  /// Brings a row, whose upper edge is at [top] on the screen, to where it can be seen.
  void _reveal(double top) {
    final page = Scrollable.of(context), clear = clearOf(page, widget.covered), place = page.position;
    final by = top < clear.top ? top - clear.top : max(0.0, top + widget.extent - clear.bottom);
    if (by != 0) place.jumpTo((place.pixels + by).clamp(place.minScrollExtent, place.maxScrollExtent));
  }

  @override
  Widget build(BuildContext context) => OneStop(
    rows: true,
    child: SliverReorderableList(
      itemExtent: widget.extent,
      itemCount: widget.count,
      onReorderItem: (from, to) {
        if (from == to) return;
        HapticFeedback.lightImpact();
        widget.onMove(from, to);
      },
      onReorderStart: (_) => HapticFeedback.selectionClick(),
      proxyDecorator: (child, _, _) => Stack(
        fit: StackFit.passthrough,
        children: [
          Positioned.fill(
            left: widget.padding,
            right: widget.padding,
            child: Panel(color: context.palette.raise, radius: BorderRadius.circular(widget.radius), shadows: context.palette.shadowMenu),
          ),
          child,
        ],
      ),
      itemBuilder: (context, i) => CallbackShortcuts(
        key: widget.keyOf(i),
        bindings: {
          const SingleActivator(LogicalKeyboardKey.arrowUp, alt: true): () => _move(i, i - 1),
          const SingleActivator(LogicalKeyboardKey.arrowDown, alt: true): () => _move(i, i + 1),
          if (widget.onRemove != null) const SingleActivator(LogicalKeyboardKey.delete): () => _remove(i),
        },
        child: widget.row(context, i),
      ),
    ),
  );
}

/// The handle of a row in a [ReorderList]. With a keyboard the arrow keys move the row, and a screen reader uses [moves] on the row itself.
class ReorderHandle extends StatefulWidget {
  const ReorderHandle({required this.index, required this.label, this.width = 40, super.key});
  final int index;

  /// What the handle is for, shown to nobody but named for tests and tools.
  final String label;
  final double width;

  @override
  State<ReorderHandle> createState() => _ReorderHandleState();
}

class _ReorderHandleState extends State<ReorderHandle> {
  /// null while the row is held up: then it lies above the page.
  late final _ReorderListState? _list = context.findAncestorStateOfType();
  final _focus = FocusNode();
  bool _focused = false;

  /// The upper edge of the row on the screen. The handle is in the middle of it.
  double get _top {
    final box = context.findRenderObject()! as RenderBox;
    return box.localToGlobal(box.size.center(Offset.zero)).dy - _list!.widget.extent / 2;
  }

  @override
  void initState() {
    super.initState();
    _take();
  }

  @override
  void didUpdateWidget(ReorderHandle old) {
    super.didUpdateWidget(old);
    _take();
  }

  /// Takes the focus when a key moved this row here, or removed the one before it.
  void _take() {
    final list = _list;
    if (list == null || list._next != widget.index) return;
    list._next = null;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!mounted) return;
      _focus.requestFocus();
      list._reveal(_top);
    });
  }

  @override
  void dispose() {
    _focus.dispose();
    super.dispose();
  }

  Drag _hold(Drag row) {
    final page = Scrollable.of(context), list = _list!.widget;
    return HeldRow(row, page.position, top: _top, height: list.extent, clear: clearOf(page, list.covered));
  }

  KeyEventResult _key(FocusNode _, KeyEvent key) {
    if (key is KeyUpEvent) return KeyEventResult.ignored;
    final to = switch (key.logicalKey) {
      LogicalKeyboardKey.arrowUp => widget.index - 1,
      LogicalKeyboardKey.arrowDown => widget.index + 1,
      _ => null,
    };
    if (to == null) return KeyEventResult.ignored;
    _list?._move(widget.index, to);
    return KeyEventResult.handled;
  }

  @override
  Widget build(BuildContext context) => ExcludeSemantics(
    child: Focus(
      focusNode: _focus,
      onKeyEvent: _key,
      debugLabel: widget.label,
      onFocusChange: (focused) => setState(() => _focused = focused),
      child: HoldListener(
        index: widget.index,
        hold: _hold,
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

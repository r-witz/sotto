import 'dart:async';

import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../backdrop/frost.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import 'words.dart';

/// What stands where in a long list whose rows are all alike.
@immutable
final class Places {
  const Places({required this.count, required this.columns, required this.step, required this.nameOf, this.top = 0, this.letters = const {}});
  final int count, columns;

  /// From one row to the next, and the room above the first one.
  final double step, top;

  /// What the bubble says at an item: its letter, its year. '' for nothing.
  final String Function(int index) nameOf;

  /// The item with which each letter begins, for a keyboard.
  final Map<String, int> letters;
}

/// The scroll bar of a long list. It appears while the list moves. Pulling it flies through the list, and a bubble beside it names the place.
class FastScroll extends StatefulWidget {
  const FastScroll({required this.scroll, required this.rush, required this.name, super.key});
  final ScrollController scroll;

  /// Becomes true while the list flies.
  final ValueNotifier<bool> rush;

  /// The name of the place that is shown now. null: there is none.
  final String? Function() name;

  @override
  State<FastScroll> createState() => _FastScrollState();
}

class _FastScrollState extends State<FastScroll> {
  static const _stays = Duration(milliseconds: 900), _rests = Duration(milliseconds: 80), _tick = Duration(milliseconds: 50);

  /// The width that a finger can take.
  static const _touch = 28.0;

  /// Shorter lists need no bar.
  static const _screens = 3;

  bool _shown = false, _held = false;
  Timer? _fades, _still;

  /// Where the finger took the bar, and where the bar was then.
  double _grip = 0, _from = 0;
  String? _name;
  final _sinceTick = Stopwatch()..start();

  @override
  void initState() {
    super.initState();
    widget.scroll.addListener(_moved);
  }

  @override
  void dispose() {
    widget.scroll.removeListener(_moved);
    _fades?.cancel();
    _still?.cancel();
    super.dispose();
  }

  bool get _long {
    if (!widget.scroll.hasClients || !widget.scroll.position.hasContentDimensions) return false;
    final page = widget.scroll.position;
    return page.maxScrollExtent >= page.viewportDimension * (_screens - 1);
  }

  void _moved() {
    if (!_long) return;
    if (!_shown) setState(() => _shown = true);
    if (!_held) _fadeLater();
  }

  void _fadeLater() {
    _fades?.cancel();
    _fades = Timer(_stays, () => setState(() => _shown = false));
  }

  double _top(double room) {
    final page = widget.scroll.position;
    return (page.pixels / page.maxScrollExtent).clamp(0.0, 1.0) * room;
  }

  void _hold(DragDownDetails finger, double room) {
    _fades?.cancel();
    _grip = finger.localPosition.dy;
    _from = _top(room);
    widget.scroll.jumpTo(widget.scroll.offset); // stops it where it is
    setState(() {
      _held = true;
      _name = widget.name();
    });
    unawaited(HapticFeedback.selectionClick());
  }

  void _pull(DragUpdateDetails finger, double room) {
    final page = widget.scroll.position, at = _from + finger.localPosition.dy - _grip;
    widget.rush.value = true;
    _still?.cancel();
    _still = Timer(_rests, () => widget.rush.value = false);
    widget.scroll.jumpTo((at / room).clamp(0.0, 1.0) * page.maxScrollExtent);
    final name = widget.name();
    if (name == _name) return;
    setState(() => _name = name);
    if (_sinceTick.elapsed < _tick) return;
    _sinceTick.reset();
    unawaited(HapticFeedback.selectionClick());
  }

  void _letGo() {
    if (!_held) return;
    _still?.cancel();
    widget.rush.value = false;
    setState(() => _held = false);
    _fadeLater();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, high = sizes.thumbHeight;
    return LayoutBuilder(
      builder: (context, box) {
        final room = box.maxHeight - high;
        if (room <= 0) return const SizedBox();
        final thumb = GestureDetector(
          behavior: HitTestBehavior.opaque,
          excludeFromSemantics: true,
          dragStartBehavior: DragStartBehavior.down,
          onVerticalDragDown: (finger) => _hold(finger, room),
          onVerticalDragUpdate: (finger) => _pull(finger, room),
          onVerticalDragEnd: (_) => _letGo(),
          onVerticalDragCancel: _letGo,
          child: Padding(
            padding: EdgeInsets.only(right: sizes.thumbMargin),
            child: Align(
              alignment: Alignment.centerRight,
              child: SizedBox(
                width: _held ? sizes.thumbWidthHeld : sizes.thumbWidth,
                height: high,
                child: Panel(color: _held ? palette.text : palette.text3, radius: Panel.round),
              ),
            ),
          ),
        );
        return IgnorePointer(
          ignoring: !_shown,
          child: AnimatedOpacity(
            opacity: _shown ? 1 : 0,
            duration: Motion.fadeOf(context, Times.topBar),
            child: ListenableBuilder(
              listenable: widget.scroll,
              child: thumb,
              builder: (context, thumb) {
                if (!_long) return const SizedBox();
                final top = _top(room);
                return Stack(
                  clipBehavior: Clip.none,
                  children: [
                    Positioned(right: 0, top: top, width: _touch, height: high, child: thumb!),
                    if (_held && (_name ?? '').isNotEmpty)
                      Positioned(right: sizes.bubbleMargin, top: top + (high - sizes.bubbleHeight) / 2, child: _Bubble(_name!)),
                  ],
                );
              },
            ),
          ),
        );
      },
    );
  }
}

class _Bubble extends StatelessWidget {
  const _Bubble(this.name);
  final String name;

  @override
  Widget build(BuildContext context) => Frost(
    color: context.palette.glass,
    radius: BorderRadius.circular(sizes.bubbleHeight / 2),
    shadows: context.palette.shadowBar,
    child: ConstrainedBox(
      constraints: BoxConstraints(minWidth: sizes.bubbleHeight, minHeight: sizes.bubbleHeight, maxHeight: sizes.bubbleHeight),
      child: Padding(
        padding: EdgeInsets.symmetric(horizontal: sizes.bubblePadding),
        child: Center(widthFactor: 1, child: Words.line(name, types.sectionTitle, color: context.palette.text, largest: 1.4)),
      ),
    ),
  );
}

import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../pages/page_frame.dart';
import '../shared/texts.dart';
import '../shared/tokens.dart' show Columns;
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/name_tile.dart';
import '../widgets/one_stop.dart';
import '../widgets/press.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';
import 'choose_pin.dart';
import 'handle.dart';
import 'recent.dart';
import '../widgets/scale.dart';

/// What the user has pinned. While the page is edited, a pin can be dragged to another place or taken away.
class Pins extends StatefulWidget {
  const Pins(this.pins, {required this.editing, super.key});
  final List<Row> pins;
  final bool editing;
  @override
  State<Pins> createState() => _PinsState();
}

class _PinsState extends State<Pins> {
  late final _sotto = Music.of(context).sotto;

  /// The pins as they are shown. While one is dragged, the others make room before the library knows of it.
  late List<Row> _pins = widget.pins;
  Row? _lifted;
  final _grid = GlobalKey();

  @override
  void didUpdateWidget(Pins old) {
    super.didUpdateWidget(old);
    if (_lifted == null || !widget.pins.contains(_lifted)) {
      _pins = widget.pins;
      _lifted = null;
    }
  }

  void _drag(Row pin, Offset at) {
    final to = PinGrid.placeAt(_grid, at, _pins.length), from = _pins.indexOf(pin);
    if (to == null || to == from) return;
    HapticFeedback.selectionClick();
    setState(
      () => _pins = [..._pins]
        ..removeAt(from)
        ..insert(to, pin),
    );
  }

  void _drop() {
    final pin = _lifted;
    if (pin == null) return;
    final from = widget.pins.indexOf(pin), to = _pins.indexOf(pin);
    setState(() => _lifted = null);
    if (from != to) _sotto.movePin(from, to);
  }

  void _move(int from, int by) => _sotto.movePin(from, from + by);

  void _unpin(Row pin) => Toasts.of(context).show(Texts.messageUnpinned(pin.name), undo: _sotto.pin(pin, false));

  @override
  Widget build(BuildContext context) {
    final editing = widget.editing, count = _pins.length, full = count % PinGrid.columns(context) == 0;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        SectionHead(
          Texts.homePinned,
          gap: PinGrid.gapAbove,
          below: 12,
          height: 28,
          end: editing && full && count < Sotto.mostPins ? _Add(onTap: () => choosePin(context)) : null,
        ),
        PinGrid(
          key: _grid,
          editing: editing,
          children: [
            for (final (i, pin) in _pins.indexed)
              if (editing)
                Semantics(
                  key: ValueKey(pin),
                  container: true,
                  label: pin.spoken,
                  customSemanticsActions: {
                    if (i > 0) const CustomSemanticsAction(label: Texts.menuMoveUp): () => _move(i, -1),
                    if (i < count - 1) const CustomSemanticsAction(label: Texts.menuMoveDown): () => _move(i, 1),
                  },
                  child: Handle(
                    onStart: (_) {
                      HapticFeedback.mediumImpact();
                      setState(() => _lifted = pin);
                    },
                    onMove: (at) => _drag(pin, at),
                    onEnd: _drop,
                    onKey: (by) {
                      if (i + by >= 0 && i + by < count) _move(i, by);
                    },
                    radius: BorderRadius.circular(sizes.pinRadius),
                    child: Opacity(
                      opacity: _lifted == pin ? Effects.liftedPin : 1,
                      child: Stack(
                        children: [
                          ExcludeFocus(
                            child: IgnorePointer(
                              child: ExcludeSemantics(
                                child: NameTile(art: Art.of(_sotto, pin), name: pin.name, onTap: null),
                              ),
                            ),
                          ),
                          Positioned(
                            right: 0,
                            top: 0,
                            child: _Cross(label: Texts.homeUnpin(pin.name), onTap: () => _unpin(pin)),
                          ),
                        ],
                      ),
                    ),
                  ),
                )
              else
                NameTile(
                  key: ValueKey(pin),
                  art: Art.of(_sotto, pin),
                  name: pin.name,
                  label: pin.spoken,
                  onTap: (from) => openRow(context, pin, from),
                  onLongPress: () => showRowMenu(context, pin),
                ),
            if (!full) const AddTile(),
          ],
        ),
      ],
    );
  }
}

/// Three tiles beside each other. When their order changes they move to their new places.
class PinGrid extends StatelessWidget {
  const PinGrid({required this.children, this.editing = false, super.key});
  final List<Widget> children;

  /// Whether the arrow keys move the tiles, not the focus.
  final bool editing;

  static const gapAbove = 18.0;

  /// Large names need wide tiles.
  static int columns(BuildContext context) => isLarge(context) ? 2 : Columns.pins(0, phone: true);

  static double _side(double width, int columns) => (width - (columns - 1) * sizes.pinGap) / columns;

  /// The number of the tile at a point of the screen, for a grid with [key]. null: there is none.
  static int? placeAt(GlobalKey key, Offset at, int count) {
    final grid = key.currentContext!,
        box = grid.findRenderObject()! as RenderBox,
        wide = columns(grid),
        side = _side(box.size.width - 2 * sizes.pageMargin, wide);
    final local = box.globalToLocal(at) - Offset(sizes.pageMargin, 0), step = side + sizes.pinGap;
    final column = (local.dx / step).floor(), row = (local.dy / step).floor(), place = row * wide + column;
    final outside = column < 0 || column >= wide || row < 0 || place >= count || local.dx % step > side || local.dy % step > side;
    return outside ? null : place;
  }

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin),
    child: LayoutBuilder(
      builder: (context, room) {
        final wide = columns(context), side = _side(room.maxWidth, wide), step = side + sizes.pinGap, rows = (children.length / wide).ceil();
        return SizedBox(
          height: rows == 0 ? 0 : rows * step - sizes.pinGap,
          child: OneStop(
            on: !editing,
            child: Stack(
              clipBehavior: Clip.none,
              children: [
                for (final (i, child) in children.indexed)
                  AnimatedPositioned(
                    key: child.key ?? ValueKey(i),
                    duration: Motion.of(context, Times.reorder),
                    curve: Motion.ease,
                    left: i % wide * step,
                    top: i ~/ wide * step,
                    width: side,
                    height: side,
                    child: child,
                  ),
              ],
            ),
          ),
        );
      },
    ),
  );
}

/// The tile after the last pin.
class AddTile extends StatelessWidget {
  const AddTile() : super(key: const ValueKey('add'));

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, radius = BorderRadius.circular(sizes.pinRadius);
    return Press(
      onTap: () => choosePin(context),
      label: Texts.homePinSomething,
      highlight: palette.fill,
      radius: radius,
      child: Panel(
        color: const Color(0x00000000),
        radius: radius,
        shadows: palette.shadowDashed,
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          spacing: 4,
          children: [
            Glyph(SottoIcons.plus, size: sizes.addTileIcon, color: palette.text2),
            Words(Texts.homePinSomething, types.addTile, color: palette.text2, lines: 2, align: TextAlign.center, largest: 1.5),
          ],
        ),
      ),
    );
  }
}

/// The small round button beside the title, when the last row of pins is full.
class _Add extends StatelessWidget {
  const _Add({required this.onTap});
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => SizedBox(
    width: 32,
    height: 28, // it stands out of the line of the title, which does not grow
    child: OverflowBox(maxHeight: 32, child: _button(context)),
  );

  Widget _button(BuildContext context) => Press(
    onTap: onTap,
    label: Texts.homePinSomething,
    shrink: Effects.iconPressScale,
    radius: Panel.round,
    child: Panel(
      color: context.palette.card,
      radius: Panel.round,
      shadows: context.palette.shadowCard,
      child: SizedBox.square(
        dimension: 32,
        child: Center(child: Glyph(SottoIcons.plus, size: 20, color: context.palette.text)),
      ),
    ),
  );
}

/// Takes a pin away. It is larger for the finger than for the eye.
class _Cross extends StatelessWidget {
  const _Cross({required this.label, required this.onTap});
  final String label;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    label: label,
    shrink: Effects.iconPressScale,
    radius: Panel.round,
    child: Padding(
      padding: const EdgeInsets.fromLTRB(9, 7, 7, 9),
      child: Panel(
        color: context.palette.tileButton,
        radius: Panel.round,
        child: SizedBox.square(
          dimension: sizes.unpin,
          child: Center(child: Glyph(SottoIcons.close, size: 15, color: context.palette.tileText)),
        ),
      ),
    ),
  );
}

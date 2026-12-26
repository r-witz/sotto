import 'dart:async';

import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../app/back.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../shared/texts.dart';
import 'buttons.dart';
import 'glyph.dart';
import 'words.dart';

/// Shows a sheet that comes up from the lower edge, and completes when it is gone. It takes the place of a sheet that is open.
///
/// [builder] gets a function that closes it.
Future<void> showSheet(BuildContext context, Widget Function(BuildContext context, VoidCallback close) builder) =>
    Layers.of(context)._show(_Layer(tint: Tint.of(context), dialog: false, builder: builder));

/// Shows a dialog in the middle of the screen, with a title.
Future<void> showDialogBox(BuildContext context, {required String title, required Widget Function(BuildContext context, VoidCallback close) builder}) =>
    Layers.of(context)._show(
      _Layer(
        tint: Tint.of(context),
        dialog: true,
        builder: (context, close) => _DialogFrame(title: title, close: close, child: builder(context, close)),
      ),
    );

final class _Layer {
  _Layer({required this.tint, required this.dialog, required this.builder});

  /// The colours of the page that opened it.
  final Tint tint;
  final bool dialog;
  final Widget Function(BuildContext context, VoidCallback close) builder;
  final gone = Completer<void>();
}

/// The place above the whole app where sheets and dialogs appear, one at a time.
class Layers extends StatefulWidget {
  const Layers({required this.child, super.key});
  final Widget child;
  @override
  State<Layers> createState() => LayersState();

  static LayersState of(BuildContext context) => context.getInheritedWidgetOfExactType<_LayersScope>()!.state;
}

class LayersState extends State<Layers> with SingleTickerProviderStateMixin implements BackTarget {
  late final _open = AnimationController(vsync: this)..addStatusListener(_settled);
  late final Back _back = Back.of(context);
  final _box = GlobalKey();
  final _scope = FocusScopeNode(debugLabel: 'layer');
  FocusNode? _before;
  _Layer? _layer;
  bool _closing = false;

  @override
  void initState() {
    super.initState();
    _back.add(this);
  }

  Future<void> _show(_Layer layer) {
    final other = _layer;
    if (other == null) _before = FocusManager.instance.primaryFocus;
    setState(() => _layer = layer);
    _closing = false;
    other?.gone.complete();
    if (other == null) _open.value = 0;
    unawaited(_open.animateTo(1, duration: Motion.of(context, layer.dialog ? Times.dialog : Times.sheet), curve: Motion.ease));
    WidgetsBinding.instance.addPostFrameCallback((_) => _scope.requestFocus());
    _back.changed();
    return layer.gone.future;
  }

  void close([double speed = 0]) {
    if (_layer == null || _closing) return;
    _closing = true;
    var time = Motion.of(context, Times.dialog);
    if (speed > 0) time = Duration(milliseconds: (_open.value / speed * 1500).round().clamp(60, 180));
    unawaited(_open.animateTo(0, duration: time, curve: Motion.ease));
    _back.changed();
  }

  void _settled(AnimationStatus status) {
    if (!_closing || status.isAnimating || _open.value > 0) return;
    final layer = _layer;
    setState(() => _layer = null);
    _closing = false;
    _before?.requestFocus();
    _before = null;
    layer?.gone.complete();
  }

  double get _height => (_box.currentContext?.findRenderObject() as RenderBox?)?.size.height ?? 1;

  void _pull(DragUpdateDetails move) {
    if (!_closing) _open.value -= move.delta.dy / _height;
  }

  void _release(double speed) {
    if (_closing) return;
    speed > 1.2 || _open.value < .6 ? close(speed) : unawaited(_open.animateTo(1, duration: Motion.of(context, Times.segment), curve: Motion.ease));
  }

  @override
  bool get canGoBack => _layer != null && !_closing;
  @override
  void backStarted() {}
  @override
  void backMoved(double left) => _open.value = 1 - (1 - left) * .4;
  @override
  void backCancelled() => _release(0);
  @override
  void goBack() => close();

  @override
  void dispose() {
    _back.remove(this);
    _open.dispose();
    _scope.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => _LayersScope(
    state: this,
    child: Stack(
      fit: StackFit.expand,
      children: [
        ExcludeFocus(excluding: _layer != null, child: widget.child),
        if (_layer case final layer?)
          Tint(
            palette: layer.tint.palette,
            accent: layer.tint.accent,
            child: BlockSemantics(
              child: FocusScope(
                node: _scope,
                onKeyEvent: (_, key) {
                  if (key.logicalKey != LogicalKeyboardKey.escape || key is! KeyDownEvent) return KeyEventResult.ignored;
                  close();
                  return KeyEventResult.handled;
                },
                child: Stack(
                  fit: StackFit.expand,
                  children: [
                    _Scrim(open: _open, color: layer.dialog ? layer.tint.palette.scrimDialog : layer.tint.palette.scrim, onTap: close),
                    if (layer.dialog) _dialog(layer) else _sheet(layer),
                  ],
                ),
              ),
            ),
          ),
      ],
    ),
  );

  Widget _content(_Layer layer) => KeyedSubtree(
    key: ObjectKey(layer),
    child: Builder(builder: (context) => layer.builder(context, close)),
  );

  Widget _sheet(_Layer layer) {
    final view = MediaQuery.of(context), palette = layer.tint.palette;
    return AnimatedBuilder(
      animation: _open,
      builder: (context, child) => Align(
        alignment: Alignment.bottomCenter,
        child: FractionalTranslation(translation: Offset(0, 1 - _open.value), child: child),
      ),
      child: GestureDetector(
        excludeFromSemantics: true,
        onVerticalDragUpdate: _pull,
        onVerticalDragEnd: (end) => _release((end.primaryVelocity ?? 0) / _height),
        child: RepaintBoundary(
          key: _box,
          child: Semantics(
            scopesRoute: true,
            explicitChildNodes: true,
            child: DecoratedBox(
              decoration: BoxDecoration(
                color: palette.sheet,
                borderRadius: BorderRadius.vertical(top: Radius.circular(sizes.menuRadius)),
              ),
              child: ConstrainedBox(
                constraints: BoxConstraints(maxHeight: view.size.height - view.padding.top - 24),
                child: Padding(
                  padding: EdgeInsets.fromLTRB(sizes.menuPadding, 0, sizes.menuPadding, view.padding.bottom + sizes.menuPadding + view.viewInsets.bottom),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Padding(
                        padding: const EdgeInsets.only(top: 10, bottom: 8),
                        child: SizedBox(
                          width: sizes.menuGrabberWidth,
                          height: sizes.menuGrabberHeight,
                          child: DecoratedBox(
                            decoration: BoxDecoration(color: palette.fill2, borderRadius: const BorderRadius.all(Radius.circular(2))),
                          ),
                        ),
                      ),
                      Flexible(child: _content(layer)),
                    ],
                  ),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _dialog(_Layer layer) {
    final view = MediaQuery.of(context), palette = layer.tint.palette;
    return AnimatedBuilder(
      animation: _open,
      builder: (context, child) => Opacity(
        opacity: _open.value,
        child: Transform.scale(scale: .97 + .03 * _open.value, child: child),
      ),
      child: Padding(
        padding: view.padding + EdgeInsets.fromLTRB(16, 16, 16, 16 + view.viewInsets.bottom),
        child: Center(
          child: Semantics(
            scopesRoute: true,
            explicitChildNodes: true,
            child: DecoratedBox(
              key: _box,
              decoration: BoxDecoration(color: palette.sheet, borderRadius: BorderRadius.circular(sizes.dialogRadius)),
              child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 420), child: _content(layer)),
            ),
          ),
        ),
      ),
    );
  }
}

class _LayersScope extends InheritedWidget {
  const _LayersScope({required this.state, required super.child});
  final LayersState state;
  @override
  bool updateShouldNotify(_LayersScope old) => state != old.state;
}

/// Darkens the app behind a sheet. Touching it closes the sheet.
class _Scrim extends StatelessWidget {
  const _Scrim({required this.open, required this.color, required this.onTap});
  final Animation<double> open;
  final Color color;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Semantics(
    label: Texts.dialogClose,
    button: true,
    onTap: onTap,
    sortKey: const OrdinalSortKey(1), // after what is in the sheet
    child: GestureDetector(
      behavior: HitTestBehavior.opaque,
      excludeFromSemantics: true,
      onTap: onTap,
      child: AnimatedBuilder(
        animation: open,
        builder: (context, _) => ColoredBox(color: color.withValues(alpha: color.a * open.value)),
      ),
    ),
  );
}

class _DialogFrame extends StatelessWidget {
  const _DialogFrame({required this.title, required this.close, required this.child});
  final String title;
  final VoidCallback close;
  final Widget child;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.all(sizes.dialogPadding),
    child: Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(
              child: Semantics(header: true, namesRoute: true, child: Words(title, types.dialogTitle, color: context.palette.text)),
            ),
            IconPress(SottoIcons.close, label: Texts.dialogClose, onTap: close),
          ],
        ),
        const SizedBox(height: 8),
        Flexible(child: child),
      ],
    ),
  );
}

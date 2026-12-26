import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../shared/tokens.dart' show TypeStyle;
import 'press.dart';
import 'words.dart';

/// Whether a field has the focus.
bool get isTyping => FocusManager.instance.primaryFocus?.context?.findAncestorWidgetOfExactType<EditableText>() != null;

/// Takes the focus from a field, and with it the keyboard from the screen. Call this whenever something else comes to lie over the field.
void stopTyping() {
  if (isTyping) FocusManager.instance.primaryFocus!.unfocus();
}

/// Where text is typed: one line, without a frame. A tap sets the cursor, a long press selects, and a small menu copies and pastes.
class TextEdit extends StatefulWidget {
  const TextEdit({
    required this.text,
    required this.focus,
    required this.style,
    required this.label,
    this.hint = '',
    this.keyboard = TextInputType.text,
    this.action = TextInputAction.done,
    this.autofill = const [],
    this.obscure = false,
    this.readOnly = false,
    this.autofocus = false,
    this.align = TextAlign.start,
    this.onChanged,
    this.onDone,
    super.key,
  });

  final TextEditingController text;
  final FocusNode focus;
  final TypeStyle style;

  /// What a screen reader calls it.
  final String label;

  /// Stands there while it is empty.
  final String hint;
  final TextInputType keyboard;
  final TextInputAction action;
  final List<String> autofill;
  final bool obscure, readOnly, autofocus;
  final TextAlign align;
  final ValueChanged<String>? onChanged;

  /// The key of the keyboard that says what comes next was pressed.
  final VoidCallback? onDone;

  @override
  State<TextEdit> createState() => _TextEditState();
}

class _TextEditState extends State<TextEdit> implements TextSelectionGestureDetectorBuilderDelegate {
  @override
  final editableTextKey = GlobalKey<EditableTextState>();
  @override
  bool get forcePressEnabled => false;
  @override
  bool get selectionEnabled => true;
  late final _gestures = TextSelectionGestureDetectorBuilder(delegate: this);
  bool _handlesShown = false;

  /// Handles are for a finger that has touched the text, not for keys, a mouse or an empty field.
  void _selected(TextSelection selection, SelectionChangedCause? cause) {
    final show =
        _gestures.shouldShowSelectionToolbar &&
        cause != null &&
        cause != SelectionChangedCause.keyboard &&
        !(widget.readOnly && selection.isCollapsed) &&
        widget.text.text.isNotEmpty;
    if (show != _handlesShown) setState(() => _handlesShown = show);
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return _gestures.buildGestureDetector(
      behavior: HitTestBehavior.translucent,
      child: Stack(
        alignment: AlignmentDirectional.centerStart,
        children: [
          ValueListenableBuilder(
            valueListenable: widget.text,
            builder: (context, now, _) => now.text.isEmpty && widget.hint.isNotEmpty
                ? ExcludeSemantics(child: Words.line(widget.hint, widget.style, color: palette.text3))
                : const SizedBox(),
          ),
          Semantics(
            label: widget.label,
            child: EditableText(
              key: editableTextKey,
              controller: widget.text,
              focusNode: widget.focus,
              style: widget.style.inColor(palette.text),
              textAlign: widget.align,
              cursorColor: palette.text,
              backgroundCursorColor: palette.text3,
              selectionColor: palette.fill2,
              selectionControls: _handles,
              showSelectionHandles: _handlesShown,
              onSelectionChanged: _selected,
              contextMenuBuilder: (_, field) => _EditMenu(field),
              keyboardAppearance: palette.isLight ? Brightness.light : Brightness.dark,
              keyboardType: widget.keyboard,
              textInputAction: widget.action,
              autofillHints: widget.autofill,
              obscureText: widget.obscure,
              autocorrect: false,
              enableSuggestions: false,
              smartDashesType: SmartDashesType.disabled,
              smartQuotesType: SmartQuotesType.disabled,
              readOnly: widget.readOnly,
              autofocus: widget.autofocus,
              rendererIgnoresPointer: true,
              onChanged: widget.onChanged,
              onEditingComplete: widget.onDone,
            ),
          ),
        ],
      ),
    );
  }
}

/// The handles at both ends of a selection.
final _handles = _Handles();

class _Handles extends TextSelectionControls with TextSelectionHandleControls {
  static const _side = 20.0;

  @override
  Size getHandleSize(double textLineHeight) => const Size.square(_side);

  @override
  Offset getHandleAnchor(TextSelectionHandleType type, double textLineHeight) => switch (type) {
    TextSelectionHandleType.left => const Offset(_side, 0),
    TextSelectionHandleType.right => Offset.zero,
    TextSelectionHandleType.collapsed => const Offset(_side / 2, -4),
  };

  @override
  Widget buildHandle(BuildContext context, TextSelectionHandleType type, double textHeight, [VoidCallback? onTap]) {
    const round = Radius.circular(_side / 2);
    return GestureDetector(
      onTap: onTap,
      child: Transform.rotate(
        // Round, except for the corner that points at the text. Below the cursor that corner is at the top.
        angle: type == TextSelectionHandleType.collapsed ? math.pi / 4 : 0,
        child: DecoratedBox(
          decoration: BoxDecoration(
            color: DefaultTextStyle.of(context).style.color,
            borderRadius: BorderRadius.only(
              topLeft: type == TextSelectionHandleType.left ? round : Radius.zero,
              topRight: type == TextSelectionHandleType.left ? Radius.zero : round,
              bottomLeft: round,
              bottomRight: round,
            ),
          ),
        ),
      ),
    );
  }
}

/// Cut, copy, paste, as far as they are possible now. The system gives their names.
class _EditMenu extends StatelessWidget {
  const _EditMenu(this.field);
  final EditableTextState field;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette,
        names = WidgetsLocalizations.of(context),
        anchors = field.contextMenuAnchors,
        above = anchors.primaryAnchor - const Offset(0, 8);
    String nameOf(ContextMenuButtonItem item) =>
        item.label ??
        switch (item.type) {
          ContextMenuButtonType.cut => names.cutButtonLabel,
          ContextMenuButtonType.copy => names.copyButtonLabel,
          ContextMenuButtonType.paste => names.pasteButtonLabel,
          ContextMenuButtonType.selectAll => names.selectAllButtonLabel,
          _ => '',
        };
    final items = [
      for (final item in field.contextMenuButtonItems)
        if (nameOf(item).isNotEmpty) item,
    ];
    if (items.isEmpty) return const SizedBox();
    return TextFieldTapRegion(
      child: Padding(
        padding: EdgeInsets.fromLTRB(8, MediaQuery.paddingOf(context).top + 8, 8, 8),
        child: CustomSingleChildLayout(
          delegate: TextSelectionToolbarLayoutDelegate(
            anchorAbove: above - Offset(8, MediaQuery.paddingOf(context).top + 8),
            anchorBelow: (anchors.secondaryAnchor ?? anchors.primaryAnchor) + Offset(-8, 8 - MediaQuery.paddingOf(context).top),
          ),
          child: Panel(
            color: palette.raise,
            radius: Panel.round,
            shadows: palette.shadowMenu,
            child: Row(
              mainAxisSize: MainAxisSize.min,
              children: [
                for (final item in items)
                  Press(
                    onTap: item.onPressed,
                    highlight: palette.fill,
                    radius: Panel.round,
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
                      child: Words(nameOf(item), types.textButton, color: palette.text),
                    ),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

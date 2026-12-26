import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../shared/texts.dart';
import 'buttons.dart';
import 'glyph.dart';
import 'scale.dart';
import 'text_edit.dart';

/// The sizes of a search field at the places where there is one.
enum FieldLook { page, tools, round, dialog }

/// The field for searching, with a cross that empties it.
class SearchField extends StatefulWidget {
  const SearchField({required this.hint, required this.onChanged, this.text, this.look = FieldLook.page, this.autofocus = false, this.onClose, super.key});
  final String hint;
  final ValueChanged<String> onChanged;

  /// Given when the page changes the text itself.
  final TextEditingController? text;
  final FieldLook look;
  final bool autofocus;

  /// The cross closes the field instead of only emptying it, and is always there.
  final VoidCallback? onClose;

  @override
  State<SearchField> createState() => _SearchFieldState();
}

class _SearchFieldState extends State<SearchField> {
  late final _text = widget.text ?? TextEditingController();
  final _focus = FocusNode();

  @override
  void dispose() {
    if (widget.text == null) _text.dispose();
    _focus.dispose();
    super.dispose();
  }

  void _clear() {
    if (widget.onClose case final close?) return close();
    _text.clear();
    widget.onChanged('');
    _focus.requestFocus();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    final (high, radius, icon, before, after, type) = switch (widget.look) {
      FieldLook.page => (sizes.field, sizes.fieldRadius, sizes.fieldIcon, 14.0, 12.0, types.finder),
      FieldLook.tools => (sizes.toolButton, sizes.toolButton / 2, 17.0, 12.0, 9.0, types.finder),
      FieldLook.round => (sizes.roundButton, sizes.roundButton / 2, 17.0, 15.0, 10.0, types.finder),
      FieldLook.dialog => (sizes.dialogField, sizes.dialogFieldRadius, 17.0, 10.0, 11.0, types.body),
    };
    final height = scaled(context, high, texts: 20),
        still = switch (widget.look) {
          FieldLook.round => palette.shadowRound,
          FieldLook.tools => palette.shadowCard,
          _ => palette.shadowField,
        };
    return ListenableBuilder(
      listenable: Listenable.merge([_text, _focus]),
      builder: (context, field) => GestureDetector(
        behavior: HitTestBehavior.opaque,
        excludeFromSemantics: true,
        onTap: _focus.requestFocus,
        child: Panel(
          color: widget.look == FieldLook.round ? palette.round : palette.card,
          radius: BorderRadius.circular(radius),
          shadows: _focus.hasFocus ? palette.shadowFieldFocus : still,
          child: SizedBox(
            height: height,
            child: Row(
              children: [
                SizedBox(width: before),
                Glyph(SottoIcons.search, size: icon, color: widget.look == FieldLook.page ? palette.text3 : palette.text2),
                SizedBox(width: after),
                Expanded(child: field!),
                if (_text.text.isEmpty && widget.onClose == null)
                  SizedBox(width: before)
                else
                  IconPress(
                    SottoIcons.close,
                    label: Texts.searchClear,
                    size: high < 44 ? high : 44,
                    color: widget.onClose == null ? null : palette.text,
                    onTap: _clear,
                  ),
              ],
            ),
          ),
        ),
      ),
      child: TextEdit(
        text: _text,
        focus: _focus,
        style: type,
        label: widget.hint,
        hint: widget.hint,
        action: TextInputAction.search,
        autofocus: widget.autofocus,
        onChanged: widget.onChanged,
        onDone: _focus.unfocus,
      ),
    );
  }
}

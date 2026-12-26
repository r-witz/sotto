import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../shared/texts.dart';
import 'buttons.dart';
import 'glyph.dart';
import 'scale.dart';
import 'words.dart';

/// The field for searching, with a cross that empties it.
class SearchField extends StatefulWidget {
  const SearchField({required this.hint, required this.onChanged, this.small = false, super.key});
  final String hint;

  /// For a dialog.
  final bool small;
  final ValueChanged<String> onChanged;

  @override
  State<SearchField> createState() => _SearchFieldState();
}

class _SearchFieldState extends State<SearchField> {
  final _text = TextEditingController(), _focus = FocusNode();

  @override
  void dispose() {
    _text.dispose();
    _focus.dispose();
    super.dispose();
  }

  void _clear() {
    _text.clear();
    widget.onChanged('');
    _focus.requestFocus();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, small = widget.small;
    return ListenableBuilder(
      listenable: Listenable.merge([_text, _focus]),
      builder: (context, _) => GestureDetector(
        behavior: HitTestBehavior.opaque,
        excludeFromSemantics: true,
        onTap: _focus.requestFocus,
        child: Panel(
          color: palette.card,
          radius: BorderRadius.circular(small ? sizes.dialogFieldRadius : sizes.fieldRadius),
          shadows: _focus.hasFocus ? palette.shadowFieldFocus : palette.shadowField,
          child: SizedBox(
            height: scaled(context, small ? sizes.dialogField : sizes.field, texts: 22),
            child: Row(
              children: [
                SizedBox(width: small ? 10 : 15),
                Glyph(SottoIcons.search, size: small ? 17 : sizes.fieldIcon, color: palette.text2),
                const SizedBox(width: 11),
                Expanded(
                  child: Stack(
                    alignment: Alignment.centerLeft,
                    children: [
                      if (_text.text.isEmpty) ExcludeSemantics(child: Words.line(widget.hint, small ? types.body : types.field, color: palette.text3)),
                      Semantics(
                        label: widget.hint,
                        child: EditableText(
                          controller: _text,
                          focusNode: _focus,
                          style: (small ? types.body : types.field).inColor(palette.text),
                          cursorColor: palette.text,
                          backgroundCursorColor: palette.text3,
                          selectionColor: palette.fill2,
                          keyboardAppearance: palette.isLight ? Brightness.light : Brightness.dark,
                          textInputAction: TextInputAction.search,
                          autocorrect: false,
                          rendererIgnoresPointer: true,
                          onChanged: widget.onChanged,
                          onTapOutside: (_) => _focus.unfocus(),
                        ),
                      ),
                    ],
                  ),
                ),
                if (_text.text.isEmpty)
                  SizedBox(width: small ? 10 : 15)
                else
                  IconPress(SottoIcons.close, label: Texts.searchClear, iconSize: 18, onTap: _clear),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

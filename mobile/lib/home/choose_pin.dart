import 'package:flutter/widgets.dart' hide Row;
import 'package:sotto/sotto.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/glyph.dart';
import '../widgets/item_row.dart';
import '../widgets/layers.dart';
import '../widgets/search_field.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';

/// Lets the user choose what stands at the top of the home page.
Future<void> choosePin(BuildContext context) => showDialogBox(context, title: Texts.pinTitle, builder: (context, _) => const _ChoosePin());

class _ChoosePin extends StatefulWidget {
  const _ChoosePin();
  @override
  State<_ChoosePin> createState() => _ChoosePinState();
}

class _ChoosePinState extends State<_ChoosePin> {
  late final Sotto _sotto = Music.of(context).sotto;
  String _find = '';

  /// What can be chosen: the pins, what was played last, and then the library. It stays in this order while the user chooses.
  late List<Row> _rows = _read();

  List<Row> _read() {
    const most = 40;
    final items = <Item>{
      if (_find.isEmpty) ..._sotto.pins,
      if (_find.isEmpty) ..._sotto.recent(most),
      ..._sotto.playlists(find: _find).take(most),
      ..._sotto.albums(find: _find).take(most),
      ..._sotto.artists(find: _find).take(most),
    };
    return [for (final item in items.take(most)) ?_sotto.row(item)];
  }

  void _press(Row row, {required bool pinned}) {
    if (!pinned && _sotto.pins.length >= Sotto.mostPins) return Toasts.of(context).show(Texts.pinTooMany);
    _sotto.pin(row, !pinned);
  }

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      Padding(
        padding: EdgeInsets.fromLTRB(sizes.dialogPadding, 0, sizes.dialogPadding, 10),
        child: SearchField(
          hint: Texts.pinFind,
          look: FieldLook.dialog,
          onChanged: (text) => setState(() {
            _find = text.trim();
            _rows = _read();
          }),
        ),
      ),
      Expanded(
        child: Ask(
          when: const {EventType.home},
          read: (sotto) => {...sotto.pins},
          builder: (context, pins) => _rows.isEmpty
              ? Padding(
                  padding: EdgeInsets.symmetric(horizontal: sizes.dialogPadding, vertical: 14),
                  child: Words(Texts.pinNothingFound, types.body, color: context.palette.text2),
                )
              : ListView.builder(
                  padding: EdgeInsets.fromLTRB(sizes.dialogPadding - ItemRow.inset, 0, sizes.dialogPadding - ItemRow.inset, 6),
                  itemExtent: ItemRow.height(context),
                  itemCount: _rows.length,
                  itemBuilder: (context, i) {
                    final row = _rows[i], pinned = pins.contains(row);
                    return ItemRow(
                      key: ValueKey(row),
                      art: Art.of(_sotto, row),
                      title: row.name,
                      detail: row.about,
                      label: row.spoken,
                      checked: pinned,
                      end: _Check(on: pinned),
                      onTap: (_) => _press(row, pinned: pinned),
                    );
                  },
                ),
        ),
      ),
    ],
  );
}

class _Check extends StatelessWidget {
  const _Check({required this.on});
  final bool on;

  @override
  Widget build(BuildContext context) => Panel(
    color: on ? context.accent.fill : const Color(0x00000000),
    radius: Panel.round,
    shadows: on ? const [] : [Shade(context.palette.track, 0, 0, 0, 2, inset: true)],
    child: SizedBox.square(
      dimension: sizes.tick,
      child: on ? Center(child: Glyph(SottoIcons.check, size: 16, color: context.accent.onFill)) : null,
    ),
  );
}

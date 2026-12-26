import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Item, Sotto;

import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/glyph.dart';
import '../widgets/menu.dart';
import '../widgets/toast.dart';
import 'shared_items.dart';

/// The menu of an album, an artist or a playlist.
Future<void> showItemMenu(BuildContext context, Item item, {required int cover, required String title, required String subtitle}) {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context), pinned = sotto.pins.contains(item);
  void pin() {
    if (!pinned && sotto.pins.length >= Sotto.mostPins) return toast.show(Texts.pinTooMany);
    final change = sotto.pin(item, !pinned);
    toast.show(pinned ? Texts.messageUnpinned(title) : Texts.messagePinned(title), undo: change);
  }

  return showMenu(
    context,
    cover: cover,
    title: title,
    subtitle: subtitle,
    items: [
      MenuItem.big(SottoIcons.pin, pinned ? Texts.menuPinned : Texts.menuPin, pin, on: pinned),
      ...sharedItems(context, item, title),
    ],
  );
}

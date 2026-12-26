import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Sotto;

import '../music/music.dart';
import '../player/player_sheet.dart';
import '../widgets/one_stop.dart';
import '../widgets/text_edit.dart';
import 'nav.dart';
import 'place.dart';

/// The keys of a keyboard that work everywhere, except while something is typed.
class Keys extends StatelessWidget {
  const Keys({required this.child, super.key});
  final Widget child;

  static const _step = Duration(seconds: 10);

  KeyEventResult _press(BuildContext context, KeyEvent event) {
    if (event is! KeyDownEvent) return KeyEventResult.ignored;
    final sotto = Music.of(context).sotto, sheet = PlayerSheet.of(context), keys = HardwareKeyboard.instance;
    void search() {
      sheet.close();
      Nav.of(context).choose(Tab.search);
    }

    if (keys.isAltPressed || keys.isMetaPressed) return KeyEventResult.ignored;
    if (keys.isControlPressed) {
      if (event.logicalKey != LogicalKeyboardKey.keyK) return KeyEventResult.ignored;
      search();
      return KeyEventResult.handled;
    }
    if (isTyping) return KeyEventResult.ignored;
    final playing = sotto.player.track != 0;
    final focus = FocusManager.instance.primaryFocus, arrows = focus != null && OneStop.usesArrows(focus);
    void seek(Duration by) => sotto.seek(Sotto.positionOf(sotto.player) + by);

    switch (event.logicalKey) {
      case LogicalKeyboardKey.arrowLeft when playing && !arrows:
        seek(-_step);
      case LogicalKeyboardKey.arrowRight when playing && !arrows:
        seek(_step);
      case LogicalKeyboardKey.space:
        sotto.setPlaying(!sotto.player.playing);
      case LogicalKeyboardKey.keyN:
        sotto.next();
      case LogicalKeyboardKey.keyP:
        sotto.previous();
      case LogicalKeyboardKey.keyF when playing:
        sheet.isShown ? sheet.close() : sheet.open();
      case LogicalKeyboardKey.keyQ when playing:
        sheet.show(Middle.queue);
      case LogicalKeyboardKey.keyL when playing:
        sheet.show(Middle.lyrics);
      case LogicalKeyboardKey.slash:
        search();
      default:
        return KeyEventResult.ignored;
    }
    return KeyEventResult.handled;
  }

  @override
  Widget build(BuildContext context) => Focus(autofocus: true, skipTraversal: true, onKeyEvent: (_, event) => _press(context, event), child: child);
}

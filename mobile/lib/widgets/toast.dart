import 'dart:async';

import 'package:flutter/semantics.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import 'press.dart';
import 'words.dart';

/// Shows the messages above the small player. There is one at a time.
class Toasts extends StatefulWidget {
  const Toasts({required this.child, super.key});
  final Widget child;
  @override
  State<Toasts> createState() => ToastsState();

  static ToastsState of(BuildContext context) => context.getInheritedWidgetOfExactType<_ToastScope>()!.host;
}

class ToastsState extends State<Toasts> {
  String _text = '';
  int _undo = 0;
  bool _shown = false;
  Timer? _end;

  /// Says for a moment what has just happened. With [undo], the number that the library gave for a change, it can be taken back.
  void show(String text, {int undo = 0}) {
    setState(() {
      _text = text;
      _undo = undo;
      _shown = true;
    });
    unawaited(SemanticsService.sendAnnouncement(View.of(context), text, Directionality.of(context)));
    _end?.cancel();
    // Somebody who uses a screen reader needs longer to reach the button.
    final slow = MediaQuery.accessibleNavigationOf(context);
    _end = Timer(undo == 0 ? Times.toastShort : (slow ? Times.toastLong * 2 : Times.toastLong), () => setState(() => _shown = false));
  }

  void _takeBack() {
    _end?.cancel();
    Music.of(context).sotto.undo(_undo);
    setState(() => _shown = false);
  }

  @override
  void dispose() {
    _end?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return _ToastScope(
      host: this,
      child: Stack(
        fit: StackFit.expand,
        children: [
          widget.child,
          Positioned(
            left: 16,
            right: 16,
            bottom: sizes.toastBottom + MediaQuery.paddingOf(context).bottom,
            child: IgnorePointer(
              ignoring: !_shown,
              child: ExcludeSemantics(
                excluding: !_shown,
                child: AnimatedSlide(
                  offset: Offset(0, _shown ? 0 : 16 / sizes.toast),
                  duration: Motion.of(context, Times.toastIn),
                  curve: Motion.ease,
                  child: AnimatedOpacity(
                    opacity: _shown ? 1 : 0,
                    duration: Motion.fadeOf(context, Times.toastFade),
                    child: Center(
                      child: DecoratedBox(
                        decoration: BoxDecoration(color: palette.text, borderRadius: BorderRadius.circular(sizes.toastRadius)),
                        child: ConstrainedBox(
                          constraints: BoxConstraints(minHeight: sizes.toast),
                          child: Padding(
                            padding: EdgeInsets.symmetric(horizontal: sizes.toastPadding),
                            child: Row(
                              mainAxisSize: MainAxisSize.min,
                              spacing: 16,
                              children: [
                                Flexible(child: Words.line(_text, types.toast, color: palette.page)),
                                if (_undo != 0)
                                  Press(
                                    onTap: _takeBack,
                                    label: Texts.messageUndo,
                                    child: Padding(
                                      padding: const EdgeInsets.symmetric(vertical: 12),
                                      child: Words(Texts.messageUndo, types.toastAction, color: palette.page),
                                    ),
                                  ),
                              ],
                            ),
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _ToastScope extends InheritedWidget {
  const _ToastScope({required this.host, required super.child});
  final ToastsState host;
  @override
  bool updateShouldNotify(_ToastScope old) => host != old.host;
}

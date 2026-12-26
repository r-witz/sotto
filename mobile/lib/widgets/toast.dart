import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import 'announce.dart';
import 'press.dart';
import 'scale.dart';
import 'words.dart';

/// Shows the messages above the small player. There is one at a time, and the newest wins.
class Toasts extends StatefulWidget {
  const Toasts({required this.child, super.key});
  final Widget child;
  @override
  State<Toasts> createState() => ToastsState();

  static ToastsState of(BuildContext context) => context.getInheritedWidgetOfExactType<_ToastScope>()!.host;
}

final class _Message {
  const _Message(this.text, {this.action = '', this.onAction, this.onGone});
  final String text, action;
  final VoidCallback? onAction, onGone;
}

class ToastsState extends State<Toasts> {
  /// The changes that Ctrl+Z takes back, the last one at the end. The library knows no more than these.
  final _changes = <int>[];
  static const _most = 32;

  _Message _message = const _Message('');
  bool _shown = false, _overDialog = false;
  Timer? _end;
  late final AppLifecycleListener _life;

  @override
  void initState() {
    super.initState();
    // The system may end an app that nobody sees without telling it.
    _life = AppLifecycleListener(onHide: _gone);
    HardwareKeyboard.instance.addHandler(_key);
  }

  /// Lets Ctrl+Z take back a change that needs no message.
  void remember(int change) {
    if (change == 0) return;
    _changes.add(change);
    if (_changes.length > _most) _changes.removeAt(0);
  }

  bool _key(KeyEvent key) {
    final keys = HardwareKeyboard.instance;
    final undoes = key is KeyDownEvent && key.logicalKey == LogicalKeyboardKey.keyZ && (keys.isControlPressed || keys.isMetaPressed);
    if (!undoes || keys.isShiftPressed) return false;
    // A text field takes back what was typed.
    if (FocusManager.instance.primaryFocus?.context?.findAncestorStateOfType<EditableTextState>() != null) return false;
    if (_shown && _message.onGone != null) {
      _act();
      return true;
    }
    if (_changes.isEmpty) return false;
    _hide();
    _takeBack(_changes.last);
    return true;
  }

  /// Says for a moment what has just happened. With [undo], the number that the library gave for a change, it can be taken back.
  void show(String text, {int undo = 0}) {
    remember(undo);
    _say(undo == 0 ? _Message(text) : _Message(text, action: Texts.messageUndo, onAction: () => _takeBack(undo)));
  }

  /// Says what went wrong, with something to do about it. It stays longer than other messages.
  void problem(String text, {String action = '', VoidCallback? onAction}) => _say(_Message(text, action: action, onAction: onAction), long: true);

  /// Tells of a change that is only made when the message has gone, by [then], so that taking it back with [undo] costs nothing.
  void later(String text, {required VoidCallback then, required VoidCallback undo}) =>
      _say(_Message(text, action: Texts.messageUndo, onAction: undo, onGone: then));

  /// Whether a dialog is open. The message then stands lower, as the small player is covered.
  set overDialog(bool yes) {
    if (yes != _overDialog) setState(() => _overDialog = yes);
  }

  void _say(_Message message, {bool long = false}) {
    _gone();
    setState(() {
      _message = message;
      _shown = true;
    });
    announce(context, message.text);
    // Somebody who uses a screen reader needs longer to reach the button.
    final slow = MediaQuery.accessibleNavigationOf(context), time = long || message.onAction != null ? Times.toastLong : Times.toastShort;
    _end = Timer(slow ? time * 2 : time, _gone);
  }

  void _takeBack(int change) {
    _changes.remove(change);
    if (!Music.of(context).sotto.undo(change)) show(Texts.messageCannotUndo);
  }

  void _act() {
    final action = _message.onAction;
    _hide();
    action?.call();
  }

  /// The time of the message is over, or another one takes its place.
  void _gone() {
    if (!_shown) return;
    final then = _message.onGone;
    _hide();
    then?.call();
  }

  void _hide() {
    _end?.cancel();
    if (mounted) setState(() => _shown = false);
  }

  @override
  void dispose() {
    HardwareKeyboard.instance.removeHandler(_key);
    _life.dispose();
    _end?.cancel();
    if (_shown) _message.onGone?.call();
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
            bottom:
                (_overDialog ? sizes.toastBottomDialog : sizes.toastBottom + dockGrowth(context)) +
                MediaQuery.paddingOf(context).bottom +
                MediaQuery.viewInsetsOf(context).bottom,
            child: IgnorePointer(
              ignoring: !_shown,
              child: ExcludeFocus(
                excluding: !_shown,
                child: ExcludeSemantics(
                  excluding: !_shown,
                  child: AnimatedSlide(
                    offset: Offset(0, _shown ? 0 : 16 / sizes.toast),
                    duration: Motion.of(context, Times.toastIn),
                    curve: Motion.ease,
                    child: AnimatedOpacity(
                      opacity: _shown ? 1 : 0,
                      duration: Motion.fadeOf(context, Times.toastFade),
                      child: Center(child: _bubble(palette)),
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

  Widget _bubble(Palette palette) => DecoratedBox(
    decoration: BoxDecoration(color: palette.text, borderRadius: BorderRadius.circular(sizes.toastRadius)),
    child: ConstrainedBox(
      constraints: BoxConstraints(minHeight: sizes.toast),
      child: Padding(
        padding: EdgeInsets.symmetric(horizontal: sizes.toastPadding),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          spacing: 16,
          children: [
            Flexible(
              child: Padding(
                padding: const EdgeInsets.symmetric(vertical: 12),
                // A name can be long, and what happened to it stands behind it.
                child: Words(_message.text, types.toast, color: palette.page, lines: 3),
              ),
            ),
            if (_message.onAction != null)
              Press(
                onTap: _act,
                child: Padding(
                  padding: const EdgeInsets.symmetric(vertical: 12),
                  child: Words(_message.action, types.toastAction, color: palette.page),
                ),
              ),
          ],
        ),
      ),
    ),
  );
}

class _ToastScope extends InheritedWidget {
  const _ToastScope({required this.host, required super.child});
  final ToastsState host;
  @override
  bool updateShouldNotify(_ToastScope old) => host != old.host;
}

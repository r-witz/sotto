import 'dart:async';

import 'package:flutter/widgets.dart';

import '../app/back.dart';
import '../design/motion.dart';
import '../widgets/text_edit.dart';

/// What the middle of the full player shows.
enum Middle { cover, lyrics, queue }

/// The full player as something that is pulled up over the app: how far it is open, from 0 to 1, and what a finger does to it.
final class PlayerSheet extends ChangeNotifier implements BackTarget {
  PlayerSheet({required TickerProvider ticker, required this.duration}) {
    _open = AnimationController(vsync: ticker)..addStatusListener(_settled);
  }

  /// The time it takes to open, or nothing with reduced motion.
  final Duration Function() duration;
  late final AnimationController _open;
  bool _wanted = false;

  Animation<double> get position => _open;

  /// Back to the cover each time the player is closed.
  final middle = ValueNotifier<Middle>(Middle.cover);

  /// Whether any of it can be seen.
  bool get isShown => _open.value > 0 || _wanted;

  /// Whether it covers the whole screen, so that nothing behind it needs to be drawn.
  bool get isFull => _open.value == 1;

  /// Shows [what], or the cover when that is shown already.
  void show(Middle what) {
    middle.value = _wanted && middle.value == what ? Middle.cover : what;
    if (!_wanted) open();
  }

  void open() => _go(true);
  void close() => _go(false);

  void _go(bool open, {double speed = 0}) {
    _wanted = open;
    if (open) stopTyping();
    final to = open ? 1.0 : 0.0, left = (to - _open.value).abs();
    if (left == 0) return notifyListeners();
    var time = duration() * left.clamp(.4, 1);
    // After a quick flick it goes on at least as fast as the finger did.
    if (speed.abs() > 1) time = Duration(microseconds: (left / speed.abs() * 1.6e6).round().clamp(80000, time.inMicroseconds.clamp(80000, 380000)));
    unawaited(_open.animateTo(to, duration: time, curve: Motion.ease));
    notifyListeners();
  }

  void _settled(AnimationStatus status) {
    if (status.isAnimating) return;
    if (!isShown) middle.value = Middle.cover;
    notifyListeners();
  }

  /// A finger pulls it. [by] is a part of the height of the screen, and up is positive.
  void pull(double by) {
    final before = isShown, full = isFull;
    _open.value += by;
    if (before != isShown || full != isFull) notifyListeners();
  }

  /// The finger leaves, with a speed in heights of the screen per second.
  void release(double speed) => _go(speed.abs() > .5 ? speed > 0 : _open.value > (_wanted ? .86 : .14), speed: speed);

  @override
  bool get canGoBack => _wanted;
  @override
  void backStarted() {}
  @override
  void backMoved(double left) {
    final full = isFull;
    _open.value = 1 - (1 - left) * .3;
    if (full != isFull) notifyListeners();
  }

  @override
  void backCancelled() => open();
  @override
  void goBack() => close();

  @override
  void dispose() {
    _open.dispose();
    middle.dispose();
    super.dispose();
  }

  static PlayerSheet of(BuildContext context) => context.getInheritedWidgetOfExactType<PlayerSheetScope>()!.sheet;
}

class PlayerSheetScope extends InheritedWidget {
  const PlayerSheetScope({required this.sheet, required super.child, super.key});
  final PlayerSheet sheet;
  @override
  bool updateShouldNotify(PlayerSheetScope old) => sheet != old.sheet;
}

/// Lets a finger pull the player up or down from this place.
class PlayerHandle extends StatelessWidget {
  const PlayerHandle({required this.child, super.key});
  final Widget child;

  @override
  Widget build(BuildContext context) {
    final sheet = PlayerSheet.of(context), height = MediaQuery.sizeOf(context).height;
    return GestureDetector(
      excludeFromSemantics: true,
      onVerticalDragUpdate: (move) => sheet.pull(-move.delta.dy / height),
      onVerticalDragEnd: (end) => sheet.release(-(end.primaryVelocity ?? 0) / height),
      onVerticalDragCancel: () => sheet.release(0),
      child: child,
    );
  }
}

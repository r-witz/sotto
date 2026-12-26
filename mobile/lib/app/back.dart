import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

/// Something that the back gesture of Android can take away: a page, the full player, a sheet.
abstract interface class BackTarget {
  /// Whether there is something to take away now.
  bool get canGoBack;

  /// Follows the finger. [left] is what is left of it, from 1 to 0.
  void backStarted();
  void backMoved(double left);
  void backCancelled();

  /// Goes back, at the end of a gesture or after a press of the button.
  void goBack();
}

/// Sends the back gesture to the target that lies on top, and tells Android whether the app has any use for it.
///
/// Flutter's own way asks every route of every tab, including those that nobody sees.
final class Back with WidgetsBindingObserver {
  Back() {
    WidgetsBinding.instance.addObserver(this);
  }

  final _targets = <BackTarget>[];
  BackTarget? _pulled;
  bool? _told;

  /// The last one added lies on top.
  void add(BackTarget target) {
    _targets.add(target);
    changed();
  }

  void remove(BackTarget target) {
    _targets.remove(target);
    if (_pulled == target) _pulled = null;
    changed();
  }

  BackTarget? get _top => _targets.where((t) => t.canGoBack).lastOrNull;

  /// Call this when [BackTarget.canGoBack] may have changed.
  void changed() {
    final any = _top != null;
    if (any == _told) return;
    _told = any;
    SystemNavigator.setFrameworkHandlesBack(any);
  }

  @override
  Future<bool> didPopRoute() async {
    final top = _top;
    top?.goBack();
    return top != null;
  }

  @override
  bool handleStartBackGesture(PredictiveBackEvent backEvent) {
    if (backEvent.isButtonEvent) return false;
    _pulled = _top?..backStarted();
    return _pulled != null;
  }

  @override
  void handleUpdateBackGestureProgress(PredictiveBackEvent backEvent) => _pulled?.backMoved(1 - backEvent.progress);

  @override
  void handleCancelBackGesture() {
    _pulled?.backCancelled();
    _pulled = null;
  }

  @override
  void handleCommitBackGesture() {
    _pulled?.goBack();
    _pulled = null;
  }

  void dispose() => WidgetsBinding.instance.removeObserver(this);

  static Back of(BuildContext context) => context.getInheritedWidgetOfExactType<BackScope>()!.back;
}

class BackScope extends InheritedWidget {
  const BackScope({required this.back, required super.child, super.key});
  final Back back;
  @override
  bool updateShouldNotify(BackScope old) => back != old.back;
}

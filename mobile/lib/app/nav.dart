import 'package:flutter/widgets.dart';

import '../widgets/text_edit.dart';
import 'page_route.dart';
import 'place.dart';

/// Where the user is: the tab, and in each tab the pages that were opened on top of each other.
///
/// Every tab is a [Navigator] that stays alive while another tab is shown, so pages come back as they were left, at the same scroll position.
final class Nav extends ChangeNotifier {
  /// Begins in [tab]. [above] is a page that is already open there.
  Nav({Tab tab = Tab.home, this.above}) : _tab = tab, _first = tab {
    histories = {for (final tab in Tab.values) tab: History._(this, tab)};
  }

  late final Map<Tab, History> histories;
  final Place? above;
  final Tab _first;
  Tab _tab;

  /// What the library tab shows.
  final shelf = ValueNotifier<Shelf>(Shelf.albums);

  Tab get tab => _tab;
  History get history => histories[_tab]!;

  /// The page on top.
  Place get place => history.places.last;

  /// What Back closes first on the page that is shown: see BackStep.
  List<Step> get steps => history.shown?.steps ?? const [];

  /// The pages with which a tab begins.
  List<PlaceRoute> firstPages(Tab tab) => [PlaceRoute(TabPlace(tab)), if (tab == _first && above != null) PlaceRoute(above!)];

  /// Whether going back leads to another page and not out of the app.
  bool get canGoBack => steps.isNotEmpty || history.places.length > 1 || _tab != Tab.home;

  /// Opens a page in the tab that is shown. [from] is the cover that was pressed: it grows into the cover of the page.
  void open(Place place, {CoverSource? from}) {
    final route = PlaceRoute(place);
    from?.fly(route.cover);
    history.navigatorKey.currentState!.push(route);
  }

  /// Shows the first page of the library tab, with [shelf].
  void openShelf(Shelf to) {
    shelf.value = to;
    histories[Tab.library]!.navigatorKey.currentState?.popUntil((route) => route.isFirst);
    if (_tab != Tab.library) choose(Tab.library);
  }

  /// Shows a tab. When it is already shown: back to its first page, and there to the top.
  void choose(Tab tab) {
    // What was begun on a first page, such as editing Home, does not wait there for the user.
    for (final step in [...steps]) {
      if (step.ends) step.close();
    }
    if (tab != _tab) {
      stopTyping();
      _tab = tab;
      notifyListeners();
    } else if (history.places.length > 1) {
      history.navigatorKey.currentState!.popUntil((route) => route.isFirst);
    } else {
      history.again.value++;
    }
  }

  /// One step back. Returns false when there is none.
  bool back() {
    if (steps.lastOrNull case final step?) {
      step.close();
      return true;
    }
    if (history.places.length > 1) {
      history.navigatorKey.currentState!.pop();
      return true;
    }
    if (_tab == Tab.home) return false;
    choose(Tab.home);
    return true;
  }

  /// Leaves the page on top, whatever is open on it.
  void leave() {
    if (history.places.length > 1) history.navigatorKey.currentState!.pop();
  }

  /// Call this when [steps] has changed.
  void stepsChanged() => _changed();

  void _changed() => WidgetsBinding.instance.addPostFrameCallback((_) {
    if (!_gone) notifyListeners();
  });
  bool _gone = false;

  static Nav of(BuildContext context) => context.getInheritedWidgetOfExactType<NavScope>()!.nav;

  @override
  void dispose() {
    _gone = true;
    shelf.dispose();
    for (final h in histories.values) {
      h.again.dispose();
    }
    super.dispose();
  }
}

class NavScope extends InheritedWidget {
  const NavScope({required this.nav, required super.child, super.key});
  final Nav nav;
  @override
  bool updateShouldNotify(NavScope old) => nav != old.nav;
}

/// The pages of one tab, the last on top.
final class History extends NavigatorObserver {
  History._(this._nav, this.tab) : places = [TabPlace(tab)];
  final Nav _nav;
  final Tab tab;

  /// Named so that it does not hide [NavigatorObserver.navigator], which is null until the tab was shown.
  final navigatorKey = GlobalKey<NavigatorState>();
  final List<Place> places;
  final _routes = <PlaceRoute>[];

  /// The route of the page on top, or null for the first page.
  PlaceRoute? get top => _routes.lastOrNull;
  PlaceRoute? _first;

  /// The route of the page that is shown, or null when the tab was never shown.
  PlaceRoute? get shown => top ?? _first;

  /// Goes up when the tab is pressed again while its first page is shown.
  final again = ValueNotifier<int>(0);

  @override
  void didPush(Route<dynamic> route, Route<dynamic>? previousRoute) {
    if (route is! PlaceRoute) return;
    if (previousRoute == null) {
      _first = route;
      return;
    }
    stopTyping();
    places.add(route.place);
    _routes.add(route);
    _nav._changed();
  }

  @override
  void didPop(Route<dynamic> route, Route<dynamic>? previousRoute) => _gone(route);
  @override
  void didRemove(Route<dynamic> route, Route<dynamic>? previousRoute) => _gone(route);

  void _gone(Route<dynamic> route) {
    if (route is! PlaceRoute || !_routes.contains(route)) return;
    stopTyping();
    places.removeAt(_routes.indexOf(route) + 1);
    _routes.remove(route);
    _nav._changed();
  }
}

/// A cover that can grow into the cover of the page it opens.
abstract interface class CoverSource {
  void fly(Object tag);
}

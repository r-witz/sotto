import 'package:flutter/widgets.dart';

import 'page_route.dart';
import 'place.dart';

/// Where the user is: the tab, and in each tab the pages that were opened on top of each other.
///
/// Every tab is a [Navigator] that stays alive while another tab is shown, so pages come back as they were left, at the same scroll position.
final class Nav extends ChangeNotifier {
  Nav() {
    histories = {for (final tab in Tab.values) tab: History._(this, tab)};
  }

  late final Map<Tab, History> histories;
  Tab _tab = Tab.home;

  /// What the library tab shows.
  final shelf = ValueNotifier<Shelf>(Shelf.albums);

  /// Leaves something that the first page of a tab is in the middle of. Going back does this first.
  VoidCallback? _leave;

  Tab get tab => _tab;
  History get history => histories[_tab]!;

  /// The page on top.
  Place get place => history.places.last;

  /// Whether going back leads to another page and not out of the app.
  bool get canGoBack => _leave != null || history.places.length > 1 || _tab != Tab.home;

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

  /// Call this when a first page begins something that going back should end, and with null when it has ended.
  void leaveWith(VoidCallback? leave) {
    _leave = leave;
    notifyListeners();
  }

  /// Shows a tab. When it is already shown: back to its first page, and there to the top.
  void choose(Tab tab) {
    _leave?.call();
    if (tab != _tab) {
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
    if (_leave case final leave?) {
      leave();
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

  void _changed() => WidgetsBinding.instance.addPostFrameCallback((_) => notifyListeners());

  static Nav of(BuildContext context) => context.getInheritedWidgetOfExactType<NavScope>()!.nav;

  @override
  void dispose() {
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

  /// Goes up when the tab is pressed again while its first page is shown.
  final again = ValueNotifier<int>(0);

  @override
  void didPush(Route<dynamic> route, Route<dynamic>? previousRoute) {
    if (route is! PlaceRoute || previousRoute == null) return;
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
    places.removeAt(_routes.indexOf(route) + 1);
    _routes.remove(route);
    _nav._changed();
  }
}

/// A cover that can grow into the cover of the page it opens.
abstract interface class CoverSource {
  void fly(Object tag);
}

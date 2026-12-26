import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SourceType;

import '../backdrop/backdrop.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../music/music.dart';
import '../player/now_playing.dart';
import '../player/player_sheet.dart';
import '../widgets/cover_hero.dart';
import '../widgets/layers.dart';
import '../widgets/toast.dart';
import 'back.dart';
import 'dock.dart';
import 'keys.dart';
import 'nav.dart';
import 'page_route.dart';
import 'place.dart';
import 'problems.dart';

/// Everything that is always there: the light behind the pages, the pages of the tabs, the small and the full player, and above them messages and
/// sheets.
class Shell extends StatefulWidget {
  const Shell({super.key});
  @override
  State<Shell> createState() => _ShellState();
}

class _ShellState extends State<Shell> with SingleTickerProviderStateMixin implements BackTarget {
  Nav _nav = Nav();
  late final Music _music = Music.of(context);
  late final Back _back = Back.of(context);
  late final _sheet = PlayerSheet(ticker: this, duration: () => Motion.of(context, Times.nowPlaying));

  @override
  void initState() {
    super.initState();
    _music.source.addListener(_startAgain);
    _nav.addListener(_back.changed);
    _sheet.addListener(_back.changed);
    _back
      ..add(this)
      ..add(_sheet);
  }

  /// Another source is in use, so nothing on the pages is true any more. Only the settings, where it was chosen, stay open.
  void _startAgain() {
    if (_music.sotto.source.type == SourceType.none) return; // the app shows something else instead
    final old = _nav, place = old.place;
    setState(() => _nav = place is SettingsPlace ? Nav(tab: old.tab, above: place) : Nav());
    _nav.addListener(_back.changed);
    _sheet.close();
    _back.changed();
    WidgetsBinding.instance.addPostFrameCallback((_) => old.dispose());
  }

  /// The pages are what lies at the bottom.
  @override
  bool get canGoBack => _nav.canGoBack;
  PlaceRoute? get _route => _nav.steps.isEmpty ? _nav.history.top : null;
  @override
  void backStarted() => _route?.handleStartBackGesture(progress: 1);
  @override
  void backMoved(double left) => _route?.handleUpdateBackGestureProgress(progress: left);
  @override
  void backCancelled() => _route?.handleCancelBackGesture();
  @override
  void goBack() {
    final route = _route;
    route != null && route.popGestureInProgress ? route.handleCommitBackGesture() : _nav.back();
  }

  @override
  void dispose() {
    _music.source.removeListener(_startAgain);
    _back
      ..remove(_sheet)
      ..remove(this);
    _sheet.dispose();
    _nav.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => NavScope(
    nav: _nav,
    child: PlayerSheetScope(
      sheet: _sheet,
      child: Toasts(
        child: Layers(
          child: Keys(
            child: Problems(
              child: ListenableBuilder(
                listenable: _sheet,
                // What the full player covers is neither drawn nor moved.
                builder: (context, child) => Stack(
                  fit: StackFit.expand,
                  children: [
                    Offstage(
                      offstage: _sheet.isFull,
                      child: TickerMode(enabled: !_sheet.isFull, child: child!),
                    ),
                    if (_sheet.isShown) const _Player(),
                  ],
                ),
                child: _Main(key: ObjectKey(_nav)),
              ),
            ),
          ),
        ),
      ),
    ),
  );
}

/// The pages with the dock.
class _Main extends StatelessWidget {
  const _Main({super.key});

  @override
  Widget build(BuildContext context) {
    final nav = Nav.of(context), music = Music.of(context);
    return ListenableBuilder(
      listenable: Listenable.merge([nav, music.track]),
      builder: (context, child) => Backdrop(
        // A page without a cover of its own has the light of what plays.
        cover: nav.place.cover(music.sotto) ?? music.track.value?.cover ?? 0,
        kind: nav.place.light,
        child: child!,
      ),
      child: const Stack(
        fit: StackFit.expand,
        children: [
          _TabPages(),
          Align(alignment: Alignment.bottomCenter, child: Dock()),
        ],
      ),
    );
  }
}

/// The histories of the tabs. One that was shown stays alive, at rest.
class _TabPages extends StatefulWidget {
  const _TabPages();
  @override
  State<_TabPages> createState() => _TabPagesState();
}

class _TabPagesState extends State<_TabPages> {
  late final Nav _nav = Nav.of(context);
  late final _heroes = {for (final tab in Tab.values) tab: HeroController(createRectTween: CoverHero.path)};
  final _seen = <Tab>{};

  @override
  void dispose() {
    for (final h in _heroes.values) {
      h.dispose();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: _nav,
    builder: (context, _) {
      _seen.add(_nav.tab);
      return Stack(
        fit: StackFit.expand,
        children: [
          for (final MapEntry(key: tab, value: history) in _nav.histories.entries)
            Offstage(
              key: ValueKey(tab),
              offstage: tab != _nav.tab,
              child: TickerMode(
                enabled: tab == _nav.tab,
                child: !_seen.contains(tab)
                    ? const SizedBox()
                    : HeroMode(
                        enabled: !MediaQuery.disableAnimationsOf(context),
                        child: Navigator(
                          key: history.navigatorKey,
                          observers: [history, _heroes[tab]!],
                          onGenerateInitialRoutes: (_, _) => _nav.firstPages(tab),
                          onGenerateRoute: (_) => null,
                        ),
                      ),
              ),
            ),
        ],
      );
    },
  );
}

/// The full player, as far as it is pulled up.
class _Player extends StatelessWidget {
  const _Player();

  @override
  Widget build(BuildContext context) {
    final sheet = PlayerSheet.of(context), music = Music.of(context);
    return AnimatedBuilder(
      animation: sheet.position,
      builder: (context, child) => FractionalTranslation(translation: Offset(0, 1 - sheet.position.value), child: child),
      child: ValueListenableBuilder(
        valueListenable: music.track,
        builder: (context, track, _) =>
            track == null ? const SizedBox() : Semantics(scopesRoute: true, explicitChildNodes: true, child: NowPlaying(track: track)),
      ),
    );
  }
}

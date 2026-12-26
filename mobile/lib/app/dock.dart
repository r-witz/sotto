import 'package:flutter/semantics.dart' show SemanticsRole;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../player/mini_player.dart';
import '../shared/texts.dart';
import '../shared/tokens.dart' show Fades;
import '../widgets/glyph.dart';
import '../widgets/one_stop.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import 'nav.dart';
import 'place.dart';
import '../widgets/words.dart';

/// The small player and the tabs at the lower edge. The page fades out behind them.
class Dock extends StatelessWidget {
  const Dock({super.key});

  /// How far the fade begins above the small player.
  static const _above = 26.0;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, safe = MediaQuery.paddingOf(context).bottom, tabs = scaled(context, sizes.tabBar, texts: 14) + safe;
    return ValueListenableBuilder(
      valueListenable: Music.of(context).track,
      builder: (context, track, _) {
        // Without the small player the page has to be gone sooner, where the tabs begin.
        final whole = _above + tabs, sooner = track == null ? _above / whole / Fades.dock.last.$1 : 1.0;
        final fade = LinearGradient(
          begin: Alignment.topCenter,
          end: Alignment.bottomCenter,
          colors: [for (final (_, alpha) in Fades.dock) palette.page.withValues(alpha: alpha)],
          stops: [for (final (at, _) in Fades.dock) at * sooner],
        );
        return Stack(
          children: [
            Positioned.fill(
              child: IgnorePointer(
                child: DecoratedBox(decoration: BoxDecoration(gradient: fade)),
              ),
            ),
            Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                const IgnorePointer(
                  child: SizedBox(height: _above, width: double.infinity),
                ),
                if (track != null)
                  Padding(
                    padding: EdgeInsets.fromLTRB(sizes.barMargin, 0, sizes.barMargin, sizes.barBottom),
                    // All of it is read before the tabs.
                    child: Semantics(
                      container: true,
                      explicitChildNodes: true,
                      child: MiniPlayer(
                        track: track,
                        veil: (fade, EdgeInsets.only(top: _above, bottom: sizes.barBottom + tabs)),
                      ),
                    ),
                  ),
                SizedBox(height: tabs, child: const _Tabs()),
              ],
            ),
          ],
        );
      },
    );
  }
}

class _Tabs extends StatelessWidget {
  const _Tabs();

  static const _all = {
    Tab.home: (SottoIcons.home, Texts.navHome),
    Tab.library: (SottoIcons.library, Texts.navLibrary),
    Tab.search: (SottoIcons.search, Texts.navSearch),
  };

  @override
  Widget build(BuildContext context) {
    final nav = Nav.of(context), palette = context.palette;
    return ListenableBuilder(
      listenable: nav,
      builder: (context, _) => Padding(
        padding: EdgeInsets.fromLTRB(12, 0, 12, MediaQuery.paddingOf(context).bottom),
        child: Semantics(
          role: SemanticsRole.tabBar,
          container: true,
          explicitChildNodes: true,
          child: OneStop(
            first: nav.tab.index,
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                for (final MapEntry(key: tab, value: (icon, name)) in _all.entries)
                  Expanded(
                    child: Press(
                      onTap: () {
                        if (tab != nav.tab) HapticFeedback.selectionClick();
                        nav.choose(tab);
                      },
                      selected: tab == nav.tab,
                      role: SemanticsRole.tab,
                      shrink: Effects.buttonPressScale,
                      child: Column(
                        mainAxisAlignment: MainAxisAlignment.center,
                        spacing: 2,
                        children: [
                          Glyph(icon, size: sizes.navIcon, color: tab == nav.tab ? context.accent.line : palette.text3),
                          Words.line(name, types.navItem, color: tab == nav.tab ? palette.text : palette.text3),
                        ],
                      ),
                    ),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

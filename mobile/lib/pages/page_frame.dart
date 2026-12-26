import 'package:flutter/widgets.dart';

import '../app/nav.dart';
import '../app/page_route.dart';
import '../app/place.dart';
import '../backdrop/frost.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/words.dart';

/// What every page has: it scrolls below the clock and behind the small player, and its title appears in a bar at the top once it has scrolled away.
class PageFrame extends StatefulWidget {
  const PageFrame({required this.title, required this.slivers, this.actions = const [], this.titleLeaves = 12, this.above, super.key});
  final String title;
  final List<Widget> slivers;

  /// Round buttons at the right of the bar.
  final List<Widget> actions;

  /// Stays at the top right instead of the bar.
  final Widget? above;

  /// How far the page scrolls until its own title is gone.
  final double titleLeaves;

  /// The height of the bar below the clock.
  static const bar = 54.0;

  @override
  State<PageFrame> createState() => _PageFrameState();
}

class _PageFrameState extends State<PageFrame> {
  final _scroll = ScrollController();
  final _scrolled = ValueNotifier<bool>(false);
  ValueNotifier<int>? _again;

  @override
  void initState() {
    super.initState();
    _scroll.addListener(() => _scrolled.value = _scroll.offset > widget.titleLeaves);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (_again != null) return;
    if (PlaceRoute.of(context)?.place case TabPlace(:final tab)) _again = Nav.of(context).histories[tab]!.again..addListener(_toTop);
  }

  void _toTop() {
    if (!_scroll.hasClients) return;
    // From far down in a big library, scrolling through all of it would only flicker.
    final near = MediaQuery.sizeOf(context).height * 2;
    if (_scroll.offset > near) _scroll.jumpTo(near);
    final time = Motion.of(context, Times.coverMove);
    time == Duration.zero ? _scroll.jumpTo(0) : _scroll.animateTo(0, duration: time, curve: Motion.ease);
  }

  @override
  void dispose() {
    _again?.removeListener(_toTop);
    _scroll.dispose();
    _scrolled.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final safe = MediaQuery.paddingOf(context), first = PlaceRoute.of(context)?.place is TabPlace;
    return Stack(
      fit: StackFit.expand,
      children: [
        CustomScrollView(
          controller: _scroll,
          slivers: [
            SliverPadding(padding: EdgeInsets.only(top: safe.top)),
            ...widget.slivers,
            SliverPadding(padding: EdgeInsets.only(bottom: sizes.pageBottom + safe.bottom)),
          ],
        ),
        if (widget.above case final above?)
          Positioned(top: safe.top + sizes.pageTop, right: 16, child: above)
        else
          Positioned(
            left: 0,
            top: 0,
            right: 0,
            height: safe.top + PageFrame.bar,
            child: _Bar(title: widget.title, scrolled: _scrolled, leading: first ? null : const _BackButton(), actions: first ? const [] : widget.actions),
          ),
      ],
    );
  }
}

class _BackButton extends StatelessWidget {
  const _BackButton();
  @override
  Widget build(BuildContext context) => RoundButton(SottoIcons.chevronLeft, label: Texts.navBack, onTap: Nav.of(context).back);
}

class _Bar extends StatelessWidget {
  const _Bar({required this.title, required this.scrolled, required this.leading, required this.actions});
  final String title;
  final ValueNotifier<bool> scrolled;
  final Widget? leading;
  final List<Widget> actions;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Stack(
      fit: StackFit.expand,
      children: [
        ValueListenableBuilder(
          valueListenable: scrolled,
          child: Frost(
            color: palette.glass,
            child: Align(
              alignment: Alignment.bottomCenter,
              child: SizedBox(
                height: 1,
                width: double.infinity,
                child: ColoredBox(color: palette.line),
              ),
            ),
          ),
          builder: (context, on, glass) => IgnorePointer(
            ignoring: !on,
            child: AnimatedOpacity(opacity: on ? 1 : 0, duration: Motion.fadeOf(context, Times.topBar), child: glass),
          ),
        ),
        Positioned(
          left: 16,
          right: 16,
          bottom: 6,
          height: 42,
          child: Row(
            spacing: 12,
            children: [
              SizedBox(width: 42, child: leading),
              Expanded(
                child: ValueListenableBuilder(
                  valueListenable: scrolled,
                  child: Words.line(title, types.settingRow, color: palette.text, align: TextAlign.center, largest: 1.6),
                  builder: (context, on, title) => ExcludeSemantics(
                    child: AnimatedOpacity(opacity: on ? 1 : 0, duration: Motion.fadeOf(context, Times.topBar), child: title),
                  ),
                ),
              ),
              if (actions.isEmpty) const SizedBox(width: 42) else ...actions,
            ],
          ),
        ),
      ],
    );
  }
}

/// The large title of the first page of a tab, with buttons beside it.
class PageHead extends StatelessWidget {
  const PageHead({required this.child, this.actions = const [], super.key});
  PageHead.text(BuildContext context, String title, {List<Widget> actions = const [], Key? key})
    : this(
        actions: actions,
        key: key,
        child: Semantics(header: true, child: Words(title, types.pageTitle, color: context.palette.text)),
      );
  final Widget child;
  final List<Widget> actions;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.fromLTRB(sizes.pageMargin, sizes.pageTop, 16, 0),
    child: ConstrainedBox(
      constraints: const BoxConstraints(minHeight: 42),
      child: Row(
        spacing: 10,
        children: [
          Expanded(
            child: Align(alignment: Alignment.centerLeft, child: child),
          ),
          ...actions,
        ],
      ),
    ),
  );
}

/// The title of a part of a page.
class SectionHead extends StatelessWidget {
  const SectionHead(this.title, {this.end, this.gap, this.below, this.height, this.opacity = 1, super.key});
  final String title;

  /// Something at the right: "Show all", or what changes the section.
  final Widget? end;

  /// The space above and below and the least height, when they are not the usual ones.
  final double? gap, below, height;

  /// Of the title.
  final double opacity;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.fromLTRB(sizes.pageMargin, gap ?? sizes.sectionGap, sizes.pageMargin, below ?? sizes.sectionHeaderGap),
    child: ConstrainedBox(
      constraints: BoxConstraints(minHeight: height ?? sizes.sectionHeader),
      child: Row(
        children: [
          Expanded(
            child: AnimatedOpacity(
              opacity: opacity,
              duration: Motion.fadeOf(context, Times.sectionFade),
              child: Semantics(header: true, child: Words(title, types.sectionTitle, color: context.palette.text)),
            ),
          ),
          ?end,
        ],
      ),
    ),
  );
}

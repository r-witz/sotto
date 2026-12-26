import 'dart:math' show max;

import 'package:flutter/rendering.dart' show RenderSliver;
import 'package:flutter/services.dart';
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
import '../widgets/fast_scroll.dart';
import '../widgets/glyph.dart';
import '../widgets/layers.dart';
import '../widgets/rush.dart';
import '../widgets/scale.dart';
import '../widgets/words.dart';
import '../widgets/heading.dart';
import '../widgets/held_row.dart';

/// What every page has: it scrolls below the clock and behind the small player, and its title appears in a bar at the top once it has scrolled away.
///
/// A long page has a scroll bar to pull, and goes where the keys Home, End, Page Up and Page Down say.
class PageFrame extends StatefulWidget {
  const PageFrame({
    required this.title,
    required this.slivers,
    this.head = const [],
    this.tools,
    this.places,
    this.order,
    this.actions = const [],
    this.titleLeaves = 12,
    this.above,
    super.key,
  });
  final String title;
  final List<Widget> slivers;

  /// What stands above [tools] and scrolls away.
  final List<Widget> head;

  /// A row that stays below the clock, on glass, when the page scrolls on. It takes the place of the bar.
  final Widget? tools;

  /// What stands where in the list below [tools], for the scroll bar.
  final Places? places;

  /// What the page is made up of. When this changes, the page goes to its beginning, and when it becomes null again back to where it was before.
  final Object? order;

  /// Round buttons at the right of the bar.
  final List<Widget> actions;

  /// Stays at the top right instead of the bar.
  final Widget? above;

  /// How far the page scrolls until its own title is gone.
  final double titleLeaves;

  /// The height of the bar below the clock.
  static const bar = 54.0;

  /// What the clock, the bar and the small player lie over.
  static EdgeInsets covered(BuildContext context) {
    return EdgeInsets.only(top: MediaQuery.paddingOf(context).top + bar, bottom: end(context) - 12);
  }

  /// The room below the last thing on a page, so that it can be seen above the small player.
  static double end(BuildContext context) => sizes.pageBottom + dockGrowth(context) + MediaQuery.paddingOf(context).bottom;

  @override
  State<PageFrame> createState() => _PageFrameState();
}

class _PageFrameState extends State<PageFrame> {
  final _scroll = ScrollController();

  /// Whether the title has gone, or the tools stand still.
  final _scrolled = ValueNotifier<bool>(false);
  final _rush = ValueNotifier<bool>(false);
  final _tools = GlobalKey();
  ValueNotifier<int>? _again;
  bool _live = true;

  /// How far the page was scrolled before it had an order.
  double _before = 0;

  @override
  void initState() {
    super.initState();
    _scroll.addListener(() => _scrolled.value = _scroll.offset > (widget.tools == null ? widget.titleLeaves : _begin));
    HardwareKeyboard.instance.addHandler(_key);
    FocusManager.instance.addListener(_follow);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _live = TickerMode.valuesOf(context).enabled;
    if (_again != null) return;
    if (PlaceRoute.of(context)?.place case TabPlace(:final tab)) _again = Nav.of(context).histories[tab]!.again..addListener(_toTop);
  }

  @override
  void didUpdateWidget(PageFrame old) {
    super.didUpdateWidget(old);
    if (old.order == widget.order || !_scroll.hasClients) return;
    if (old.order == null) _before = _scroll.offset;
    if (widget.order == null) {
      _scroll.jumpTo(_before);
    } else if (_scroll.offset > _begin) {
      _scroll.jumpTo(_begin);
    }
  }

  /// How far the page has scrolled when the list begins right below the bar or the tools.
  double get _begin {
    final tools = _tools.currentContext?.findRenderObject();
    return tools is RenderSliver ? tools.constraints.precedingScrollExtent - MediaQuery.paddingOf(context).top : 0;
  }

  /// How much of a list can be seen between the bar and the small player.
  double get _shownHeight => _scroll.position.viewportDimension - PageFrame.end(context) - PageFrame.bar - MediaQuery.paddingOf(context).top;

  void _toTop() {
    if (!_scroll.hasClients) return;
    // From far down in a big library, scrolling through all of it would only flicker.
    final near = MediaQuery.sizeOf(context).height * 2;
    if (_scroll.offset > near) _scroll.jumpTo(near);
    _go(0);
  }

  void _go(double to) {
    final place = _scroll.position, at = to.clamp(place.minScrollExtent, place.maxScrollExtent), time = Motion.of(context, Times.coverMove);
    time == Duration.zero || (at - place.pixels).abs() > place.viewportDimension * 2
        ? _scroll.jumpTo(at)
        : _scroll.animateTo(at, duration: time, curve: Motion.ease);
  }

  /// The keys of a list, while this page is what lies on top and no text is being typed.
  bool _key(KeyEvent key) {
    if (key is KeyUpEvent || !_live || !mounted || !_scroll.hasClients) return false;
    final focus = FocusManager.instance.primaryFocus?.context, keys = HardwareKeyboard.instance;
    if (keys.isControlPressed || keys.isAltPressed || keys.isMetaPressed) return false;
    if (!(PlaceRoute.of(context)?.isCurrent ?? false) || Layers.of(context).isOpen) return false;
    if (key.logicalKey == LogicalKeyboardKey.escape) return key is KeyDownEvent && Nav.of(context).back();
    if (focus?.widget is EditableText || focus?.findAncestorWidgetOfExactType<EditableText>() != null) return false;
    final page = _scroll.position, step = _shownHeight;
    switch (key.logicalKey) {
      case LogicalKeyboardKey.home:
        _go(0);
      case LogicalKeyboardKey.end:
        _go(page.maxScrollExtent);
      case LogicalKeyboardKey.pageUp:
        _go(page.pixels - step);
      case LogicalKeyboardKey.pageDown:
        _go(page.pixels + step);
      default:
        final places = widget.places, index = places?.letters[key.character?.toUpperCase()];
        if (index == null) return false;
        _go(_begin + places!.top + index ~/ places.columns * places.step);
    }
    return true;
  }

  /// Brings what gets the focus by a key to where it can be seen. Flutter would leave it behind the small player.
  void _follow() {
    if (!_live || FocusManager.instance.highlightMode != FocusHighlightMode.traditional) return;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      final focus = FocusManager.instance.primaryFocus, at = focus?.context;
      if (!mounted || at == null || !at.mounted || at.widget is EditableText || !_scroll.hasClients) return;
      final page = Scrollable.maybeOf(at);
      // What stays below the clock is always seen.
      if (page?.position != _scroll.position || at.findAncestorWidgetOfExactType<PinnedHeaderSliver>() != null) return;
      final clear = clearOf(page!, PageFrame.covered(context)), there = focus!.rect;
      final by = there.top < clear.top ? there.top - clear.top : max(0.0, there.bottom - clear.bottom);
      if (by != 0) _scroll.jumpTo((_scroll.offset + by).clamp(_scroll.position.minScrollExtent, _scroll.position.maxScrollExtent));
    });
  }

  /// The name of what stands beside the thumb of the scroll bar now: the first item at the beginning, the last one at the end.
  String? _placeName() {
    final places = widget.places;
    if (places == null || places.count == 0) return null;
    final page = _scroll.position, part = page.maxScrollExtent > 0 ? (page.pixels / page.maxScrollExtent).clamp(0.0, 1.0) : 0.0;
    final row = ((page.pixels - _begin + part * _shownHeight - places.top) / places.step).floor();
    return places.nameOf((row < 0 ? 0 : row * places.columns).clamp(0, places.count - 1));
  }

  @override
  void dispose() {
    HardwareKeyboard.instance.removeHandler(_key);
    FocusManager.instance.removeListener(_follow);
    _again?.removeListener(_toTop);
    _scroll.dispose();
    _scrolled.dispose();
    _rush.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final safe = MediaQuery.paddingOf(context), first = PlaceRoute.of(context)?.place is TabPlace, tools = widget.tools;
    return Stack(
      fit: StackFit.expand,
      children: [
        Rush(
          on: _rush,
          child: CustomScrollView(
            controller: _scroll,
            slivers: [
              // The tools stop where another thing that stays ends, so an empty one stands below the clock.
              if (tools == null) SliverPadding(padding: EdgeInsets.only(top: safe.top)) else PinnedHeaderSliver(child: SizedBox(height: safe.top)),
              ...widget.head,
              if (tools != null)
                PinnedHeaderSliver(
                  key: _tools,
                  child: Stack(
                    clipBehavior: Clip.none,
                    children: [
                      Positioned(
                        left: 0,
                        right: 0,
                        top: -safe.top,
                        bottom: 0,
                        child: _Glass(on: _scrolled),
                      ),
                      tools,
                    ],
                  ),
                ),
              ...widget.slivers,
              SliverPadding(padding: EdgeInsets.only(bottom: PageFrame.end(context))),
            ],
          ),
        ),
        // Not while the page is edited: the handles are at the same edge.
        if (widget.above == null)
          Positioned.fill(
            top: safe.top + PageFrame.bar + 8,
            bottom: PageFrame.end(context) - 8,
            child: FastScroll(scroll: _scroll, rush: _rush, name: _placeName),
          ),
        if (widget.above case final above?)
          Positioned(top: safe.top + sizes.pageTop, right: 16, child: above)
        else if (tools == null)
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

/// The glass behind the bar or the tools, there only while something passes below it.
class _Glass extends StatelessWidget {
  const _Glass({required this.on});
  final ValueNotifier<bool> on;

  @override
  Widget build(BuildContext context) => ValueListenableBuilder(
    valueListenable: on,
    child: Frost(
      color: context.palette.glass,
      child: Align(
        alignment: Alignment.bottomCenter,
        child: SizedBox(
          height: 1,
          width: double.infinity,
          child: ColoredBox(color: context.palette.line),
        ),
      ),
    ),
    builder: (context, on, glass) => IgnorePointer(
      ignoring: !on,
      child: AnimatedOpacity(opacity: on ? 1 : 0, duration: Motion.fadeOf(context, Times.topBar), child: glass),
    ),
  );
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
        _Glass(on: scrolled),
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
                  // It must not take the taps on the buttons of the page below it.
                  builder: (context, on, title) => IgnorePointer(
                    child: ExcludeSemantics(
                      child: AnimatedOpacity(opacity: on ? 1 : 0, duration: Motion.fadeOf(context, Times.topBar), child: title),
                    ),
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
  const PageHead({required this.child, this.actions = const [], this.height = 42, super.key});
  PageHead.text(BuildContext context, String title, {List<Widget> actions = const [], double height = 42, Key? key})
    : this(
        height: height,
        actions: actions,
        key: key,
        child: Heading(1, child: Words(title, types.pageTitle, color: context.palette.text)),
      );
  final Widget child;
  final List<Widget> actions;

  /// At least. The room of a round button.
  final double height;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.fromLTRB(sizes.pageMargin, sizes.pageTop, 16, 0),
    child: ConstrainedBox(
      constraints: BoxConstraints(minHeight: height),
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
              child: Heading(2, child: Words(title, types.sectionTitle, color: context.palette.text)),
            ),
          ),
          ?end,
        ],
      ),
    ),
  );
}

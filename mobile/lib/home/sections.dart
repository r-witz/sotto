import 'dart:math' as math;

import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../app/nav.dart';
import '../app/place.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../music/music.dart';
import '../pages/page_frame.dart';
import '../shared/texts.dart';
import '../shared/tokens.dart' show Columns;
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/tile.dart';
import '../widgets/toggle.dart';
import 'handle.dart';

/// A part of the library on the home page, and whether the user wants to see it.
@immutable
final class HomeSection {
  const HomeSection._(this.section, this.albums, this.playlists, {required this.on});

  /// null when there is nothing in it.
  static HomeSection? read(Sotto sotto, Section section, {required bool on, required int most}) {
    final albums = <Album>[], playlists = <Playlist>[];
    for (final row in sotto.home(section, most)) {
      if (row.kind == Kind.album) {
        if (sotto.album(row.id) case final album?) albums.add(album);
      } else if (row.kind == Kind.playlist) {
        if (sotto.playlist(row.id) case final playlist?) playlists.add(playlist);
      }
    }
    return albums.isEmpty && playlists.isEmpty ? null : HomeSection._(section, albums, playlists, on: on);
  }

  final Section section;
  final List<Album> albums;
  final List<Playlist> playlists;
  final bool on;

  String get name => switch (section) {
    Section.added => Texts.homeRecentlyAdded,
    Section.playlists => Texts.homeYourPlaylists,
    Section.unplayed => Texts.homeNotPlayedYet,
    Section.forgotten => Texts.homeNotPlayedInAWhile,
    Section.artists => Texts.homeYourArtists,
  };

  /// Where "Show all" leads. null: there is no list of exactly this.
  Shelf? get shelf => switch (section) {
    Section.added => Shelf.albums,
    Section.playlists => Shelf.playlists,
    Section.artists => Shelf.artists,
    Section.unplayed || Section.forgotten => null,
  };
}

/// The sections of the home page. While it is edited they can be switched off and moved.
///
/// While one is dragged, all of them fold to a strip, so that the whole order fits on the screen.
class Sections extends StatefulWidget {
  const Sections(this.sections, {required this.editing, super.key});
  final List<HomeSection> sections;
  final bool editing;
  @override
  State<Sections> createState() => _SectionsState();
}

class _SectionsState extends State<Sections> with SingleTickerProviderStateMixin {
  static final _gap = sizes.sectionStripGap, _step = sizes.sectionStrip + _gap;

  late final _sotto = Music.of(context).sotto;
  late final _edge = createTicker((_) => _scrollAtEdge());
  final _keys = {for (final section in Section.values) section: GlobalKey(debugLabel: section.name)};

  /// A handle must stay the same one while it is dragged, although the section around it is built differently when it folds.
  final _handles = {for (final section in Section.values) section: GlobalKey(debugLabel: 'handle of ${section.name}')};

  /// The order while a section is dragged.
  List<HomeSection>? _order;
  Section? _lifted;

  /// Where the finger is on the screen, and how far below the upper edge of the strip it holds it.
  double _finger = 0, _hold = 0;

  /// How high the sections were before they folded.
  Map<Section, double> _heights = const {};

  /// Where the sections begin, counted from the start of the page.
  double _begin = 0;

  ScrollPosition get _page => Scrollable.of(context).position;

  /// Where the sections begin on the screen. After a jump this is right at once, before the next layout.
  double get _top => _begin - _page.pixels;

  void _start(Section section, Offset at) {
    final sections = widget.sections, i = sections.indexWhere((s) => s.section == section), page = _page;
    RenderBox boxOf(Section s) => _keys[s]!.currentContext!.findRenderObject()! as RenderBox;
    _heights = {for (final s in sections) s.section: boxOf(s.section).size.height};
    _begin = (context.findRenderObject()! as RenderBox).localToGlobal(Offset.zero).dy + page.pixels;
    HapticFeedback.mediumImpact();
    setState(() {
      _order = sections;
      _lifted = section;
      _finger = at.dy;
      _hold = boxOf(section).globalToLocal(at).dy - sizes.sectionGap;
    });
    // The strip of this section lies under the finger, wherever the others have gone.
    page.jumpTo((_begin + i * _step + _gap + _hold - _finger).clamp(0, double.infinity));
  }

  void _move(Offset at) {
    if (_order == null) return;
    setState(() => _finger = at.dy);
    _sort();
    final high = MediaQuery.sizeOf(context).height;
    if (_finger < 70 || _finger > high - 150) {
      if (!_edge.isActive) _edge.start();
    } else {
      _edge.stop();
    }
  }

  /// Puts the section where its strip is.
  void _sort() {
    final order = _order!, from = order.indexWhere((s) => s.section == _lifted);
    final to = ((_finger - _hold - _top - _gap + _step / 2) / _step).floor().clamp(0, order.length - 1);
    if (to == from) return;
    HapticFeedback.selectionClick();
    setState(
      () => _order = [...order]
        ..removeAt(from)
        ..insert(to, order[from]),
    );
  }

  void _scrollAtEdge() {
    if (_order == null) return;
    final page = _page;
    // No further than to where the last strip can be seen.
    final last = _begin + _order!.length * _step - page.viewportDimension + PageFrame.end(context);
    final to = (page.pixels + (_finger < 70 ? -7 : 7)).clamp(0.0, math.max(page.pixels, last)).toDouble();
    if (to == page.pixels) return;
    setState(() => page.jumpTo(to));
    _sort();
  }

  void _drop() {
    final order = _order;
    if (order == null) return;
    _edge.stop();
    final page = _page, i = order.indexWhere((s) => s.section == _lifted);
    var above = 0.0;
    for (final s in order.take(i)) {
      above += _heights[s.section] ?? 0;
    }
    final strip = i * _step + _gap;
    setState(() => _order = _lifted = null);
    // Its title stays where it is when the sections unfold.
    page.jumpTo((page.pixels + above + sizes.sectionGap - strip).clamp(0, double.infinity));
    _save(order);
  }

  /// Sections with nothing in them are not shown, but keep their place after the others.
  void _save(List<HomeSection> order) {
    final shown = {for (final s in order) s.section};
    _sotto.homeOrder = [
      for (final s in order) (s.section, s.on),
      for (final hidden in _sotto.homeOrder)
        if (!shown.contains(hidden.$1)) hidden,
    ];
  }

  void _by(int i, int by) {
    if (i + by < 0 || i + by >= widget.sections.length) return;
    final order = [...widget.sections], section = order.removeAt(i);
    _save(order..insert(i + by, section));
  }

  void _switch(HomeSection section, bool on) =>
      _save([for (final s in widget.sections) s.section == section.section ? HomeSection._(s.section, s.albums, s.playlists, on: on) : s]);

  @override
  void didUpdateWidget(Sections old) {
    super.didUpdateWidget(old);
    if (_order != null && !widget.editing) _order = _lifted = null;
  }

  @override
  void dispose() {
    _edge.dispose();
    super.dispose();
  }

  Widget _section(HomeSection section, {required bool folded}) => _SectionView(
    key: _keys[section.section],
    handle: _handles[section.section]!,
    section: section,
    editing: widget.editing,
    folded: folded,
    lifted: section.section == _lifted,
    onSwitch: (on) => _switch(section, on),
    onStart: (at) => _start(section.section, at),
    onMove: _move,
    onEnd: _drop,
    onBy: (by) => _by(widget.sections.indexWhere((s) => s.section == section.section), by),
  );

  @override
  Widget build(BuildContext context) {
    final order = _order;
    if (order == null) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (final section in widget.sections)
            if (section.on || widget.editing) _section(section, folded: false),
        ],
      );
    }
    final i = order.indexWhere((s) => s.section == _lifted);
    return SizedBox(
      // With room below, so that the page can scroll to where the finger is.
      height: order.length * _step + MediaQuery.sizeOf(context).height,
      child: Stack(
        clipBehavior: Clip.none,
        children: [
          for (final (at, section) in order.indexed)
            if (at != i)
              AnimatedPositioned(
                key: ValueKey(section.section),
                duration: Motion.of(context, Times.reorder),
                curve: Motion.ease,
                left: 0,
                right: 0,
                top: at * _step,
                height: _step,
                child: _section(section, folded: true),
              ),
          Positioned(left: 0, right: 0, top: _finger - _hold - _gap - _top, height: _step, child: _section(order[i], folded: true)),
        ],
      ),
    );
  }
}

class _SectionView extends StatelessWidget {
  const _SectionView({
    required this.handle,
    required this.section,
    required this.editing,
    required this.folded,
    required this.lifted,
    required this.onSwitch,
    required this.onStart,
    required this.onMove,
    required this.onEnd,
    required this.onBy,
    super.key,
  });
  final Key handle;
  final HomeSection section;
  final bool editing, folded, lifted;
  final ValueChanged<bool> onSwitch;
  final ValueChanged<Offset> onStart, onMove;
  final VoidCallback onEnd;
  final ValueChanged<int> onBy;

  /// The switch needs more height for a finger than the line has. The page must not move when editing begins.
  Widget _tools(BuildContext context) => SizedBox(
    width: 92,
    height: sizes.sectionHeader,
    child: OverflowBox(
      maxHeight: sizes.iconButton,
      child: Transform.translate(offset: const Offset(10, 0), child: _row(context)),
    ),
  );

  Widget _row(BuildContext context) => w.Row(
    spacing: 8,
    children: [
      Toggle(
        on: section.on,
        label: Texts.homeShowSection(section.name),
        onChanged: onSwitch,
        actions: {
          const CustomSemanticsAction(label: Texts.menuMoveUp): () => onBy(-1),
          const CustomSemanticsAction(label: Texts.menuMoveDown): () => onBy(1),
        },
      ),
      ExcludeSemantics(
        child: Handle(
          key: handle,
          onStart: onStart,
          onMove: onMove,
          onEnd: onEnd,
          onKey: onBy,
          radius: const BorderRadius.all(Radius.circular(10)),
          child: SizedBox(
            width: 40,
            height: 36,
            child: Center(child: Glyph(SottoIcons.grip, size: 20, color: context.palette.text3)),
          ),
        ),
      ),
    ],
  );

  @override
  Widget build(BuildContext context) {
    final nav = Nav.of(context), shelf = section.shelf;
    final head = SectionHead(
      section.name,
      gap: folded ? 0 : null,
      below: folded ? 8 : null,
      opacity: section.on ? 1 : Effects.hiddenSectionTitle,
      end: editing
          ? _tools(context)
          : (shelf == null ? null : TextPress(Texts.homeShowAll, label: '${Texts.homeShowAll}, ${section.name}', onTap: () => nav.openShelf(shelf))),
    );
    final grid = _Grid(section, folded: folded);
    if (!editing) {
      return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [head, grid]);
    }
    final still = ExcludeFocus(
      child: IgnorePointer(
        child: ExcludeSemantics(
          child: AnimatedOpacity(opacity: section.on ? 1 : Effects.hiddenSectionGrid, duration: Motion.fadeOf(context, Times.sectionFade), child: grid),
        ),
      ),
    );
    if (!folded) return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [head, still]);
    return Padding(
      padding: EdgeInsets.only(top: _SectionsState._gap),
      child: Stack(
        children: [
          if (lifted)
            Positioned.fill(
              left: 10,
              right: 10,
              child: Panel(color: context.palette.raise, radius: BorderRadius.circular(sizes.sectionStripRadius), shadows: context.palette.shadowMenu),
            ),
          Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              head,
              Expanded(
                child: ShaderMask(
                  blendMode: BlendMode.dstIn,
                  shaderCallback: (box) => const LinearGradient(
                    begin: Alignment.topCenter,
                    end: Alignment.bottomCenter,
                    colors: [Color(0xff000000), Color(0x00000000)],
                    stops: [.3, 1],
                  ).createShader(box),
                  child: ClipRect(
                    child: OverflowBox(alignment: Alignment.topCenter, maxHeight: double.infinity, child: still),
                  ),
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }
}

/// The covers of a section, all built at once: there are only four.
class _Grid extends StatelessWidget {
  const _Grid(this.section, {required this.folded});
  final HomeSection section;
  final bool folded;

  @override
  Widget build(BuildContext context) {
    final columns = Columns.homeSection(0, phone: true), playlists = section.playlists.isNotEmpty;
    final tiles = [
      for (final album in section.albums) AlbumTile(key: ValueKey(album.id), album: album),
      for (final playlist in section.playlists) PlaylistTile(key: ValueKey(playlist.id), playlist: playlist),
    ];
    return Padding(
      padding: EdgeInsets.fromLTRB(sizes.pageMargin, playlists && !folded ? sizes.stackTop : 0, sizes.pageMargin, 0),
      child: Column(
        spacing: playlists ? sizes.stackRowGapTight : sizes.gridRowGap,
        children: [
          for (var i = 0; i < tiles.length; i += columns)
            w.Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              spacing: sizes.gridColumnGap,
              children: [for (var j = i; j < i + columns; j++) Expanded(child: j < tiles.length ? tiles[j] : const SizedBox())],
            ),
        ],
      ),
    );
  }
}

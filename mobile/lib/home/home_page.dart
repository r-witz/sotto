import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../app/back_step.dart';
import '../app/nav.dart';
import '../app/place.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../pages/page_frame.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/no_music.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import '../widgets/status_buttons.dart';
import '../widgets/words.dart';
import 'pins.dart';
import 'recent.dart';
import 'sections.dart';
import '../widgets/heading.dart';

/// The first page: what the user has pinned, what was played last, and sections of the library.
///
/// It can be edited where it stands. Then pins have crosses, and sections have switches and handles.
class HomePage extends StatefulWidget {
  const HomePage({super.key});
  @override
  State<HomePage> createState() => _HomePageState();
}

/// What the page shows.
typedef _Shown = ({List<Row> pins, List<Row> recent, List<HomeSection> sections, bool firstDay});

class _HomePageState extends State<HomePage> {
  late final _nav = Nav.of(context);
  late final _music = Music.of(context);
  bool _editing = false;

  void _edit(bool on) {
    if (on == _editing) return;
    // The sections that are switched off come last, where they do not stand between the others.
    if (on) {
      final order = _music.sotto.homeOrder;
      _music.sotto.homeOrder = [...order.where((s) => s.$2), ...order.where((s) => !s.$2)];
    }
    setState(() => _editing = on);
  }

  _Shown _read(Sotto sotto) {
    const most = 4; // rows, and tiles of a section
    final playing = _music.track.value?.album, pins = [...sotto.pins];
    // What plays now stands in the small player already.
    final before = [
      for (final row in sotto.recent(6))
        if (row.kind != Kind.album || row.id != playing) row,
    ];
    final firstDay = pins.isEmpty && before.isEmpty;
    final order = firstDay ? const [(Section.playlists, true), (Section.unplayed, true)] : sotto.homeOrder;
    return (
      pins: pins,
      recent: firstDay ? [...sotto.home(Section.added, 5)] : before.take(pins.isEmpty ? 5 : (pins.length <= 3 ? 3 : most)).toList(),
      sections: [for (final (section, on) in order) ?HomeSection.read(sotto, section, on: on, most: most)],
      firstDay: firstDay,
    );
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: _music.track,
    builder: (context, _) => Ask(
      when: const {EventType.library, EventType.home, EventType.likes, EventType.playlists},
      read: _read,
      builder: (context, shown) {
        final editing = _editing && !shown.firstDay;
        return BackStep(
          open: _editing,
          ends: true,
          onBack: () => _edit(false),
          child: PageFrame(
            title: Texts.homeTitle,
            above: editing ? DoneButton(text: Texts.homeDone, onTap: () => _edit(false)) : null,
            slivers: [
              SliverToBoxAdapter(
                child: PageHead(
                  actions: [
                    if (!editing) ...[
                      const AwayButton(),
                      if (!shown.firstDay) RoundButton.quiet(SottoIcons.pencil, label: Texts.homeEdit, onTap: () => _edit(true)),
                      const SettingsButton(),
                    ],
                  ],
                  child: Heading(
                    1,
                    child: Semantics(
                      label: Texts.appName,
                      child: Glyph(SottoIcons.wordmark, size: sizes.logoHeight, color: context.palette.text),
                    ),
                  ),
                ),
              ),
              SliverToBoxAdapter(child: _Find(onTap: () => _nav.choose(Tab.search))),
              SliverToBoxAdapter(
                child: OnceMusic(
                  page: (context) => Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      if (shown.pins.isNotEmpty) ...[
                        Pins(shown.pins, editing: editing),
                        if (shown.recent.isNotEmpty) Recent(shown.recent),
                      ] else
                        RecentTiles(shown.recent, firstDay: shown.firstDay),
                      Sections(shown.sections, editing: editing),
                    ],
                  ),
                ),
              ),
            ],
          ),
        );
      },
    ),
  );
}

/// Looks like the field of the search page and leads there.
class _Find extends StatelessWidget {
  const _Find({required this.onTap});
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Padding(
    padding: EdgeInsets.fromLTRB(sizes.pageMargin, 16, sizes.pageMargin, 0),
    child: Press(
      onTap: onTap,
      label: Texts.navSearch,
      radius: BorderRadius.circular(sizes.fieldRadius),
      child: Panel(
        color: context.palette.card,
        radius: BorderRadius.circular(sizes.fieldRadius),
        shadows: context.palette.shadowField,
        child: SizedBox(
          height: scaled(context, sizes.field, texts: 22),
          child: Padding(
            padding: const EdgeInsets.only(left: 14, right: 6),
            child: w.Row(
              spacing: 10,
              children: [
                Glyph(SottoIcons.search, size: sizes.fieldIcon, color: context.palette.text3),
                Expanded(child: Words.line(Texts.navSearch, types.field, color: context.palette.text3)),
              ],
            ),
          ),
        ),
      ),
    ),
  );
}

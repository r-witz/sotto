import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Event, EventType, Sotto, SourceType;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/first_scan.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../sign_in/add_folder.dart';
import 'bars.dart';
import 'buttons.dart';
import 'empty.dart';
import 'words.dart';

/// Shows [page] once there is music, and before that why there is none yet.
class OnceMusic extends StatelessWidget {
  const OnceMusic({required this.page, super.key});
  final Widget Function(BuildContext context) page;

  @override
  Widget build(BuildContext context) => ValueListenableBuilder(
    valueListenable: Music.of(context).stock,
    builder: (context, stock, _) => switch (stock) {
      Stock.music => page(context),
      Stock.looking => const _Looking(),
      Stock.none => const _None(),
    },
  );
}

class _None extends StatelessWidget {
  const _None();
  @override
  Widget build(BuildContext context) => Music.of(context).sotto.source.type == SourceType.local
      ? Empty(
          title: Texts.scanNothingFound,
          detail: Texts.scanNothingFoundDetail,
          action: SolidButton(Texts.welcomeChooseFolder, onTap: () => unawaited(chooseFolder(context))),
        )
      : const Empty(title: Texts.scanEmptyLibrary, detail: Texts.scanEmptyLibraryDetail);
}

/// The first scan: how much it has found.
class _Looking extends StatefulWidget {
  const _Looking();
  @override
  State<_Looking> createState() => _LookingState();
}

class _LookingState extends State<_Looking> {
  late final Sotto _sotto = Music.of(context).sotto;
  late final StreamSubscription<Event> _events;
  late int _found = _sotto.tracks().length;
  Timer? _next;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen((e) {
      // Numbers that change more often cannot be read.
      if (e.type == EventType.scan || e.type == EventType.library) _next ??= Timer(const Duration(milliseconds: 250), _count);
    });
  }

  void _count() {
    _next = null;
    final found = _sotto.tracks().length;
    if (found != _found) setState(() => _found = found);
  }

  @override
  void dispose() {
    _next?.cancel();
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.fromLTRB(24, 78, 24, 24),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Bars.waiting(size: 20, color: context.palette.text),
        const SizedBox(height: 16),
        Semantics(liveRegion: true, child: Words(Texts.scanRunning, types.emptyTitle, color: context.palette.text)),
        Padding(
          padding: const EdgeInsets.only(top: 4),
          child: Words(_found == 0 ? Texts.scanWaitingForFirst : Texts.scanFound(_found), types.body, color: context.palette.text2),
        ),
      ],
    ),
  );
}

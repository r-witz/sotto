import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, SottoException;

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/rows.dart';
import '../widgets/words.dart';

/// How many tracks there are, or how far reading them has come, and the arrow that looks for changes.
class ScanHead extends StatelessWidget {
  const ScanHead({super.key});

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.scan, EventType.library},
    read: (sotto) {
      final scan = sotto.scanState;
      return (running: scan.running, done: scan.done, total: scan.total, tracks: scan.running && scan.total > 0 ? 0 : sotto.tracks().length);
    },
    builder: (context, now) => CardHead(
      now.running && now.total > 0 ? Texts.scanReading(now.done, now.total) : Texts.countTracks(now.tracks),
      end: Transform.translate(
        offset: const Offset(9, 0),
        child: _Again(running: now.running),
      ),
    ),
  );
}

/// The round arrow. It turns while the library looks for changes, and always comes to a stop upright.
class _Again extends StatefulWidget {
  const _Again({required this.running});
  final bool running;
  @override
  State<_Again> createState() => _AgainState();
}

class _AgainState extends State<_Again> with SingleTickerProviderStateMixin {
  late final _turn = AnimationController(vsync: this, duration: Times.refreshTurn)..addStatusListener(_turned);

  void _turned(AnimationStatus status) {
    if (status != AnimationStatus.completed) return;
    _turn.value = 0;
    if (widget.running) _go();
  }

  void _go() {
    if (_turn.isAnimating || MediaQuery.disableAnimationsOf(context)) return;
    unawaited(_turn.forward());
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (widget.running) _go();
  }

  @override
  void didUpdateWidget(_Again old) {
    super.didUpdateWidget(old);
    if (widget.running) _go();
  }

  void _look() {
    try {
      Music.of(context).sotto.scan();
      _go();
    } on SottoException {
      // There is no source any more, and this page is about to go.
    }
  }

  @override
  void dispose() {
    _turn.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => RotationTransition(
    turns: _turn.drive(CurveTween(curve: Motion.ease)),
    child: IconPress(SottoIcons.refresh, label: Texts.scanAgain, iconSize: 17, size: 36, color: context.palette.text3, onTap: _look),
  );
}

/// How many files could not be read, as the last row of a card.
class UnreadableRow extends StatelessWidget {
  const UnreadableRow(this.count, {super.key});
  final int count;

  @override
  Widget build(BuildContext context) => Align(
    alignment: Alignment.centerLeft,
    child: Words(Texts.scanUnreadable(count), types.settingDetail, color: context.palette.text2),
  );
}

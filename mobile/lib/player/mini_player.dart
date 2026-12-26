import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../backdrop/frost.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/bars.dart';
import '../widgets/buttons.dart';
import '../widgets/cover.dart';
import '../widgets/glyph.dart';
import '../widgets/late.dart';
import '../widgets/press.dart';
import '../widgets/progress.dart';
import '../widgets/scale.dart';
import 'player_sheet.dart';
import '../widgets/words.dart';

/// The small player above the tabs. A press or a pull upwards opens the full player, a swipe sideways changes the track.
class MiniPlayer extends StatelessWidget {
  const MiniPlayer({required this.track, required this.veil, super.key});
  final Track track;

  /// The fade of the dock, which lies below the glass.
  final (Gradient, EdgeInsets) veil;

  static double height(BuildContext context) => scaled(context, 66, texts: 36);

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, sotto = Music.of(context).sotto;
    return PlayerHandle(
      child: Frost(
        color: palette.glass,
        radius: const BorderRadius.all(Radius.circular(22)),
        shadows: palette.shadowBar,
        veil: veil,
        child: SizedBox(
          height: height(context),
          child: Stack(
            children: [
              Positioned(
                left: 20,
                right: 20,
                top: 0,
                child: ProgressLine(color: context.accent.line, track: palette.track, height: 2.5),
              ),
              ValueListenableBuilder(
                valueListenable: Music.of(context).player,
                builder: (context, player, _) => w.Row(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    Expanded(
                      child: Press(
                        label: '${track.title}, ${track.by}',
                        hint: Texts.playerOpen,
                        radius: const BorderRadius.all(Radius.circular(22)),
                        onTap: PlayerSheet.of(context).open,
                        child: _Swipe(
                          onNext: player.canNext ? sotto.next : null,
                          onPrevious: player.canPrevious ? () => _back(sotto) : null,
                          cover: Padding(
                            padding: const EdgeInsets.only(left: 11, right: 12),
                            child: SizedBox.square(dimension: 44, child: Cover(track.cover, radius: 13, ring: false)),
                          ),
                          child: Column(
                            mainAxisAlignment: MainAxisAlignment.center,
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: [
                              Words.line(track.title, types.barTitle, color: palette.text),
                              Words.line(track.by, types.barDetail, color: palette.text2),
                            ],
                          ),
                        ),
                      ),
                    ),
                    const SizedBox(width: 12),
                    Center(
                      child: _PlayPause(playing: player.playing, waiting: player.waiting, onTap: () => sotto.setPlaying(!player.playing)),
                    ),
                    const SizedBox(width: 12),
                    Center(
                      child: IconPress(SottoIcons.next, label: Texts.playerNext, iconSize: 25, color: palette.text, onTap: player.canNext ? sotto.next : null),
                    ),
                    const SizedBox(width: 6),
                  ],
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }

  /// A swipe always means the track before, also in the middle of this one.
  static void _back(Sotto sotto) => sotto
    ..seek(Duration.zero)
    ..previous();
}

class _PlayPause extends StatelessWidget {
  const _PlayPause({required this.playing, required this.waiting, required this.onTap});
  final bool playing, waiting;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, accent = context.accent, colour = palette.isLight ? accent.onFill : palette.text;
    return Press(
      onTap: onTap,
      label: playing ? Texts.playerPause : Texts.playerPlay,
      shrink: .92,
      radius: Panel.round,
      child: Panel(
        color: palette.isLight ? accent.fill : palette.fill2,
        radius: Panel.round,
        child: SizedBox.square(
          dimension: 40,
          child: Center(
            child: Late(
              waiting: waiting,
              builder: (context, late) =>
                  late ? Bars.waiting(size: 16, color: colour) : Glyph(playing ? SottoIcons.pause : SottoIcons.play, size: 21, color: colour),
            ),
          ),
        ),
      ),
    );
  }
}

/// Lets the texts follow a finger sideways, and changes the track when it goes far enough. The cover stays where it is.
class _Swipe extends StatefulWidget {
  const _Swipe({required this.onNext, required this.onPrevious, required this.cover, required this.child});
  final VoidCallback? onNext, onPrevious;
  final Widget cover, child;
  @override
  State<_Swipe> createState() => _SwipeState();
}

class _SwipeState extends State<_Swipe> {
  double _by = 0;
  bool _held = false;

  void _end() {
    final by = _by;
    setState(() {
      _by = 0;
      _held = false;
    });
    final change = by < -56 ? widget.onNext : (by > 56 ? widget.onPrevious : null);
    if (change == null) return;
    HapticFeedback.selectionClick();
    change();
  }

  @override
  Widget build(BuildContext context) => GestureDetector(
    excludeFromSemantics: true,
    behavior: HitTestBehavior.opaque,
    onHorizontalDragUpdate: (move) => setState(() {
      _held = true;
      _by += move.delta.dx;
    }),
    onHorizontalDragEnd: (_) => _end(),
    onHorizontalDragCancel: () => setState(() {
      _by = 0;
      _held = false;
    }),
    child: w.Row(
      children: [
        widget.cover,
        Expanded(
          child: ClipRect(
            child: AnimatedSlide(
              offset: Offset(_by * .5 / 200, 0),
              duration: _held ? Duration.zero : Motion.of(context, Times.toastFade),
              curve: Motion.ease,
              child: SizedBox(
                width: 200,
                child: Opacity(opacity: (1 - _by.abs() / 180).clamp(.2, 1), child: widget.child),
              ),
            ),
          ),
        ),
      ],
    ),
  );
}

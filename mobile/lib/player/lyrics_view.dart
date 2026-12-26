import 'dart:async';

import 'package:flutter/rendering.dart' show RenderAbstractViewport;
import 'package:flutter/services.dart' show HapticFeedback;
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart';

import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../music/beat.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/bars.dart';
import '../widgets/fade_edges.dart';
import '../widgets/late.dart';
import '../widgets/press.dart';
import '../widgets/words.dart';

/// The lyrics of a track. When their times are known, the line that is sung is bright and stays in view, and pressing a line plays from there.
class LyricsView extends StatelessWidget {
  const LyricsView({required this.track, super.key});
  final int track;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.lyrics},
    about: track,
    read: (sotto) {
      try {
        return (sotto.lyrics(track), true);
      } on SottoException {
        return (null, false);
      }
    },
    builder: (context, answer) {
      final (lyrics, some) = answer;
      if (lyrics != null) return _Lines(key: ValueKey(track), lyrics: lyrics);
      if (some) {
        return Padding(
          padding: const EdgeInsets.fromLTRB(24, 46, 24, 0),
          child: Align(
            alignment: Alignment.topLeft,
            child: Late(waiting: true, builder: (context, late) => late ? Bars.waiting(size: 20, color: context.palette.text2) : const SizedBox()),
          ),
        );
      }
      return Padding(
        padding: const EdgeInsets.fromLTRB(24, 46, 24, 0),
        child: Align(
          alignment: Alignment.topLeft,
          child: Words(Texts.playerNoLyrics, types.body, color: context.palette.text2),
        ),
      );
    },
  );
}

class _Lines extends StatefulWidget {
  const _Lines({required this.lyrics, super.key});
  final Lyrics lyrics;
  @override
  State<_Lines> createState() => _LinesState();
}

class _LinesState extends State<_Lines> {
  late final Music _music = Music.of(context);
  late final Beat _beat = _music.beat;
  late final List<GlobalKey> _keys = [for (final _ in widget.lyrics.lines) GlobalKey()];
  final _scroll = ScrollController();
  int _now = -1;

  /// While the user reads somewhere else, the lyrics do not scroll away under the finger.
  bool _reading = false;
  Timer? _back;

  static const _every = Duration(milliseconds: 200);

  @override
  void initState() {
    super.initState();
    if (widget.lyrics.times == null) return;
    _beat.add(_look, _every);
    _music.player.addListener(_look);
    WidgetsBinding.instance.addPostFrameCallback((_) => _look(atOnce: true));
  }

  void _look({bool atOnce = false}) {
    if (!mounted) return;
    final now = Sotto.positionOf(_music.player.value), times = widget.lyrics.times!;
    var line = -1;
    for (var i = 0; i < times.length && times[i] <= now; i++) {
      if (widget.lyrics.lines[i].isNotEmpty) line = i;
    }
    if (line == _now) return;
    setState(() => _now = line);
    if (line < 0 || _reading) return;
    final box = _keys[line].currentContext?.findRenderObject();
    if (box == null) return;
    // It comes to rest a bit above the middle, where the eye looks first.
    final place = _scroll.position, to = RenderAbstractViewport.of(box).getOffsetToReveal(box, 0).offset - place.viewportDimension * .36;
    final target = to.clamp(place.minScrollExtent, place.maxScrollExtent), time = atOnce ? Duration.zero : Motion.of(context, Times.nowPlaying);
    time == Duration.zero ? _scroll.jumpTo(target) : unawaited(_scroll.animateTo(target, duration: time, curve: Motion.ease));
  }

  void _touched() {
    _reading = true;
    _back?.cancel();
    _back = Timer(const Duration(seconds: 4), () => _reading = false);
  }

  /// The lyrics follow again at once, since this line is what the user was looking for.
  void _playFrom(Duration time) {
    _back?.cancel();
    _reading = false;
    HapticFeedback.selectionClick();
    _music.sotto.seek(time);
  }

  @override
  void dispose() {
    _back?.cancel();
    _beat.remove(_look);
    _music.player.removeListener(_look);
    _scroll.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    final (:lines, :times) = widget.lyrics;
    return Listener(
      onPointerDown: (_) => _touched(),
      child: FadeEdges(
        child: SingleChildScrollView(
          controller: _scroll,
          padding: const EdgeInsets.fromLTRB(24, 26, 24, 120),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              for (final (i, line) in lines.indexed)
                if (line.isEmpty)
                  SizedBox(key: _keys[i], height: 20)
                else
                  Press(
                    key: _keys[i],
                    selected: times == null ? null : i == _now,
                    onTap: times == null ? null : () => _playFrom(times[i]),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(vertical: 7),
                      child: TweenAnimationBuilder(
                        tween: ColorTween(end: times == null || i == _now ? palette.text : palette.text3),
                        duration: Motion.of(context, Times.lyric),
                        builder: (context, color, _) => Words(line, types.lyric, color: color!),
                      ),
                    ),
                  ),
            ],
          ),
        ),
      ),
    );
  }
}

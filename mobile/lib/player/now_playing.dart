import 'dart:math' as math;

import 'package:flutter/services.dart' show HapticFeedback;
import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../backdrop/backdrop.dart';
import '../backdrop/bake.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/track_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/cover.dart';
import '../widgets/glyph.dart';
import '../widgets/press.dart';
import '../widgets/progress.dart' show pixelTime;
import '../widgets/scrubber.dart';
import 'lyrics_view.dart';
import 'output_menu.dart';
import 'player_sheet.dart';
import 'queue_view.dart';
import '../widgets/words.dart';
import '../widgets/heading.dart';
import '../widgets/scale.dart';

/// The full player.
class NowPlaying extends StatelessWidget {
  const NowPlaying({required this.track, super.key});
  final Track track;

  @override
  Widget build(BuildContext context) =>
      ValueListenableBuilder(valueListenable: PlayerSheet.of(context).middle, builder: (context, middle, _) => _build(context, middle));

  Widget _build(BuildContext context, Middle middle) {
    final music = Music.of(context),
        show = PlayerSheet.of(context).show,
        sotto = music.sotto,
        screen = MediaQuery.sizeOf(context),
        safe = MediaQuery.paddingOf(context);
    // Large text needs room, which the cover gives up.
    final grown = scaled(context, 0, texts: 100, title: types.nowTitle.lineHeight);
    final side = math.max(120.0, math.min(screen.width - 68, screen.height - safe.vertical - 420 - grown));
    return Backdrop(
      cover: track.cover,
      kind: BackdropKind.player,
      child: Builder(
        builder: (context) => Padding(
          padding: safe,
          child: Column(
            children: [
              PlayerHandle(child: _Top(track: track)),
              Expanded(
                child: switch (middle) {
                  Middle.cover => PlayerHandle(
                    child: Padding(
                      padding: const EdgeInsets.only(top: 14),
                      child: Center(
                        child: SizedBox.square(
                          dimension: side,
                          child: Cover(track.cover, radius: 30, ring: false, shadows: context.palette.shadowCoverNow),
                        ),
                      ),
                    ),
                  ),
                  Middle.lyrics => Padding(
                    padding: const EdgeInsets.only(top: 14),
                    child: LyricsView(track: track.id),
                  ),
                  Middle.queue => const Padding(padding: EdgeInsets.only(top: 14), child: QueueView()),
                },
              ),
              const SizedBox(height: 14),
              _Names(track: track, lyrics: middle == Middle.lyrics, onLyrics: () => show(Middle.lyrics)),
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 24),
                child: _Position(music: music, track: track),
              ),
              const SizedBox(height: 8),
              ValueListenableBuilder(
                valueListenable: music.player,
                builder: (context, player, _) => Column(
                  children: [
                    w.Row(
                      mainAxisAlignment: MainAxisAlignment.center,
                      spacing: 40,
                      children: [
                        IconPress(SottoIcons.previous, label: Texts.playerPrevious, size: 48, iconSize: 30, color: context.palette.text, onTap: sotto.previous),
                        PlayButton(
                          icon: player.playing ? SottoIcons.pause : SottoIcons.play,
                          waiting: player.waiting,
                          label: player.playing ? Texts.playerPause : Texts.playerPlay,
                          onTap: () => sotto.setPlaying(!player.playing),
                        ),
                        IconPress(
                          SottoIcons.next,
                          label: Texts.playerNext,
                          size: 48,
                          iconSize: 30,
                          color: context.palette.text,
                          onTap: player.canNext ? sotto.next : null,
                        ),
                      ],
                    ),
                    const SizedBox(height: 14),
                    Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 18),
                      child: w.Row(
                        spacing: 12,
                        children: [
                          IconPress(
                            SottoIcons.shuffle,
                            label: Texts.playerShuffle,
                            toggles: true,
                            on: player.shuffle,
                            onTap: () => sotto.setShuffle(!player.shuffle),
                          ),
                          Expanded(
                            child: _QueuePill(on: middle == Middle.queue, onTap: () => show(Middle.queue)),
                          ),
                          IconPress(
                            player.repeat == Repeat.one ? SottoIcons.repeatOne : SottoIcons.repeat,
                            label: switch (player.repeat) {
                              Repeat.off => Texts.playerRepeatOff,
                              Repeat.all => Texts.playerRepeatAll,
                              Repeat.one => Texts.playerRepeatOne,
                            },
                            on: player.repeat != Repeat.off,
                            onTap: () => sotto.setRepeat(Repeat.values[(player.repeat.index + 1) % 3]),
                          ),
                        ],
                      ),
                    ),
                  ],
                ),
              ),
              const SizedBox(height: 12),
            ],
          ),
        ),
      ),
    );
  }
}

/// Close, what it plays from, and the menu.
class _Top extends StatelessWidget {
  const _Top({required this.track});
  final Track track;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
    child: ColoredBox(
      color: const Color(0x00000000), // so that all of it can be pulled
      child: w.Row(
        spacing: 12,
        children: [
          RoundButton(SottoIcons.chevronDown, label: Texts.playerClose, onTap: PlayerSheet.of(context).close),
          Expanded(
            child: Column(
              children: [
                Heading(1, child: Words.line(Texts.playerNowPlaying, types.nowHeader, color: context.palette.text)),
                Words.line(track.albumTitle, types.nowHeaderDetail, color: context.palette.text2),
              ],
            ),
          ),
          RoundButton(SottoIcons.more, label: Texts.albumMore, onTap: () => showTrackMenu(context, track)),
        ],
      ),
    ),
  );
}

/// Title and artist between the two buttons for lyrics and liking.
class _Names extends StatelessWidget {
  const _Names({required this.track, required this.lyrics, required this.onLyrics});
  final Track track;
  final bool lyrics;
  final VoidCallback onLyrics;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 16),
      child: w.Row(
        spacing: 4,
        children: [
          Panel(
            color: lyrics ? palette.round : const Color(0x00000000),
            radius: Panel.round,
            child: IconPress(SottoIcons.lyrics, label: Texts.playerLyrics, toggles: true, color: lyrics ? palette.text : null, onTap: onLyrics),
          ),
          Expanded(
            child: Column(
              children: [
                Words.title(track.title, types.nowTitle, color: palette.text, align: TextAlign.center),
                Words.line(track.by, types.nowArtist, color: palette.text2),
              ],
            ),
          ),
          IconPress(
            track.liked ? SottoIcons.heartFill : SottoIcons.heart,
            label: Texts.playerLike,
            toggles: true,
            on: track.liked,
            onTap: () {
              HapticFeedback.lightImpact();
              Music.of(context).sotto.like(track, !track.liked);
            },
          ),
        ],
      ),
    );
  }
}

/// The times, the format and the slider.
class _Position extends StatefulWidget {
  const _Position({required this.music, required this.track});
  final Music music;
  final Track track;
  @override
  State<_Position> createState() => _PositionState();
}

class _PositionState extends State<_Position> {
  final _at = ValueNotifier<double>(0);

  /// Whole seconds, so that the times are only built again when they change.
  final _second = ValueNotifier<int>(0);
  bool _held = false;

  Duration get _length => widget.music.player.value.length;

  @override
  void initState() {
    super.initState();
    widget.music.player.addListener(_restart);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _restart();
  }

  void _restart() {
    final wide = (MediaQuery.sizeOf(context).width - 48) * MediaQuery.devicePixelRatioOf(context);
    widget.music.beat.add(_move, pixelTime(widget.music.player.value, wide));
    _move();
  }

  void _move() {
    if (_held) return;
    final length = _length.inMicroseconds, now = Sotto.positionOf(widget.music.player.value);
    _at.value = length == 0 ? 0 : now.inMicroseconds / length;
    _second.value = now.inSeconds;
  }

  void _drag(double to) {
    _held = true;
    _second.value = (_length * to).inSeconds;
  }

  void _done(double to) {
    _held = false;
    widget.music.sotto.seek(_length * to);
  }

  @override
  void dispose() {
    widget.music.player.removeListener(_restart);
    widget.music.beat.remove(_move);
    _at.dispose();
    _second.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final colour = context.palette.text2;
    return Column(
      children: [
        ValueListenableBuilder(
          valueListenable: _second,
          // Its lower edge lies on the room of the slider.
          child: Transform.translate(
            offset: const Offset(0, 2),
            child: QualityButton(track: widget.track),
          ),
          builder: (context, second, quality) => w.Row(
            crossAxisAlignment: CrossAxisAlignment.end,
            children: [
              Expanded(
                child: Padding(
                  padding: const EdgeInsets.only(bottom: 2),
                  // The bar below says both times to a screen reader.
                  child: ExcludeSemantics(
                    child: Words(timeOf(Duration(seconds: second)), types.nowTime, color: colour),
                  ),
                ),
              ),
              quality!,
              Expanded(
                child: Padding(
                  padding: const EdgeInsets.only(bottom: 2),
                  child: ExcludeSemantics(
                    child: Words(
                      timeLeftOf(Duration(seconds: _length.inSeconds - second)),
                      types.nowTime,
                      color: colour,
                      align: TextAlign.right,
                    ),
                  ),
                ),
              ),
            ],
          ),
        ),
        Scrubber(
          value: _at,
          label: Texts.playerPosition,
          step: _length.inSeconds == 0 ? .05 : (10 / _length.inSeconds).clamp(0, 1),
          say: (value) => Texts.playerPositionValue(timeOf(_length * value), timeOf(_length)),
          onChanged: _drag,
          onDone: _done,
        ),
      ],
    );
  }
}

/// How much is still to come. Pressing it shows what.
class _QueuePill extends StatelessWidget {
  const _QueuePill({required this.on, required this.onTap});
  final bool on;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.queue, EventType.track},
    read: (sotto) {
      final queue = sotto.queue, left = queue.tracks.length - queue.current - 1;
      return (left, sotto.lengthOf(queue.tracks, queue.current + 1));
    },
    builder: (context, left) {
      final palette = context.palette, colour = on ? palette.page : palette.text;
      return Press(
        onTap: onTap,
        label: Texts.playerUpNext,
        toggled: on,
        shrink: .98,
        radius: Panel.round,
        child: Panel(
          color: on ? palette.text : palette.round,
          radius: Panel.round,
          shadows: palette.shadowRound,
          child: ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 46),
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 20),
              child: w.Row(
                mainAxisAlignment: MainAxisAlignment.center,
                spacing: 10,
                children: [
                  Glyph(SottoIcons.queue, size: 18, color: colour),
                  Flexible(
                    child: Words.line(
                      switch (left) {
                        (0, _) => Texts.playerLastTrack,
                        (final tracks, _) when isLarge(context) => Texts.countTracks(tracks),
                        (final tracks, final time) => Texts.playerQueueLeft(Texts.countTracks(tracks), lengthOf(time)),
                      },
                      types.nowPill,
                      color: colour,
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      );
    },
  );
}

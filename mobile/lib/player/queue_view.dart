import 'package:flutter/semantics.dart' show CustomSemanticsAction;
import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart' hide Row;
import 'package:flutter/widgets.dart' as w show Row;
import 'package:sotto/sotto.dart';

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/track_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/cover.dart';
import '../widgets/empty.dart';
import '../widgets/fade_edges.dart';
import '../widgets/glyph.dart';
import '../widgets/press.dart';
import '../widgets/scale.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';

/// How long everything takes that comes after the current track. Zero when that is too much to add up while drawing.
Duration timeLeft(Queue queue) {
  const most = 1000;
  final from = queue.current + 1, tracks = queue.tracks;
  if (tracks.length - from > most) return Duration.zero;
  var all = Duration.zero;
  for (var i = from; i < tracks.length; i++) {
    all += tracks[i].length;
  }
  return all;
}

/// What comes next: to play, move or remove.
class QueueView extends StatefulWidget {
  const QueueView({super.key});
  @override
  State<QueueView> createState() => _QueueViewState();
}

class _QueueViewState extends State<QueueView> {
  late final Sotto _sotto = Music.of(context).sotto;

  void _remove(Track track, int entry) => Toasts.of(context).show(Texts.messageRemovedFromQueue(track.title), undo: _sotto.queueRemove(entry));

  void _move(Queue queue, int from, int to) {
    if (from == to) return;
    final first = queue.current + 1, before = first + (to > from ? to + 1 : to);
    _sotto.queueMove(queue.entries[first + from], before < queue.entries.length ? queue.entries[before] : 0);
    HapticFeedback.lightImpact();
  }

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.queue, EventType.track, EventType.library, EventType.likes},
    read: (sotto) => sotto.queue,
    builder: (context, queue) {
      final first = queue.current + 1, count = queue.tracks.length - first, high = scaled(context, 58, texts: 36);
      if (count <= 0) return Empty(title: Texts.playerNothingUpNext, detail: Texts.playerNothingUpNextDetail);
      return Column(
        children: [
          _Head(queue: queue, count: count),
          Expanded(
            child: FadeEdges(
              top: 0,
              child: CustomScrollView(
                slivers: [
                  SliverReorderableList(
                    itemExtent: high,
                    itemCount: count,
                    onReorderItem: (from, to) => _move(queue, from, to),
                    onReorderStart: (_) => HapticFeedback.selectionClick(),
                    proxyDecorator: (child, _, _) => Panel(
                      color: context.palette.raise,
                      radius: const BorderRadius.all(Radius.circular(10)),
                      shadows: context.palette.shadowFloating,
                      child: child,
                    ),
                    itemBuilder: (context, i) {
                      final track = queue.tracks[first + i], entry = queue.entries[first + i];
                      return _Entry(
                        key: ValueKey(entry),
                        index: i,
                        track: track,
                        onTap: () => _sotto.queueGo(entry),
                        onRemove: () => _remove(track, entry),
                        onMoveUp: i == 0 ? null : () => _move(queue, i, i - 1),
                        onMoveDown: i == count - 1 ? null : () => _move(queue, i, i + 1),
                      );
                    },
                  ),
                  const SliverToBoxAdapter(child: SizedBox(height: 44)),
                ],
              ),
            ),
          ),
        ],
      );
    },
  );
}

class _Head extends StatelessWidget {
  const _Head({required this.queue, required this.count});
  final Queue queue;
  final int count;

  @override
  Widget build(BuildContext context) {
    final time = timeLeft(queue);
    return Padding(
      padding: const EdgeInsets.fromLTRB(24, 10, 24, 6),
      child: w.Row(
        children: [
          Expanded(
            child: Words(
              time == Duration.zero ? Texts.countTracks(count) : '${Texts.countTracks(count)}, ${lengthOf(time)}',
              types.queueHead,
              color: context.palette.text2,
            ),
          ),
          Press(
            onTap: () => Toasts.of(context).show(Texts.messageQueueCleared, undo: Music.of(context).sotto.queueClear()),
            label: Texts.playerClearQueue,
            child: Padding(
              padding: const EdgeInsets.symmetric(vertical: 8),
              child: Words(Texts.playerClearQueue, types.queueClear, color: context.palette.text2),
            ),
          ),
        ],
      ),
    );
  }
}

class _Entry extends StatelessWidget {
  const _Entry({
    required this.index,
    required this.track,
    required this.onTap,
    required this.onRemove,
    required this.onMoveUp,
    required this.onMoveDown,
    super.key,
  });
  final int index;
  final Track track;
  final VoidCallback onTap, onRemove;
  final VoidCallback? onMoveUp, onMoveDown;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return w.Row(
      children: [
        Expanded(
          child: Press(
            onTap: onTap,
            onLongPress: () => showTrackMenu(context, track),
            label: '${track.title}, ${track.artistName}',
            // The cross and the handle need eyes. These do the same without them.
            actions: {
              CustomSemanticsAction(label: Texts.playerRemoveFromQueue(track.title)): onRemove,
              const CustomSemanticsAction(label: Texts.menuMoveUp): ?onMoveUp,
              const CustomSemanticsAction(label: Texts.menuMoveDown): ?onMoveDown,
            },
            highlight: palette.fill,
            child: Padding(
              padding: const EdgeInsets.only(left: 24, right: 12),
              child: w.Row(
                spacing: 12,
                children: [
                  SizedBox.square(dimension: 42, child: Cover(track.cover, radius: 12, ring: false)),
                  Expanded(
                    child: Column(
                      mainAxisAlignment: MainAxisAlignment.center,
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Words.line(track.title, types.queueTitle, color: palette.text),
                        Words.line(track.artistName, types.trackDetail, color: palette.text2),
                      ],
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
        ExcludeSemantics(
          child: IconPress(SottoIcons.close, label: Texts.playerRemoveFromQueue(track.title), iconSize: 16, color: palette.text3, onTap: onRemove),
        ),
        ExcludeSemantics(
          child: ReorderableDragStartListener(
            index: index,
            child: SizedBox(
              width: 46,
              height: 44,
              child: Align(
                alignment: const Alignment(-.35, 0),
                child: Glyph(SottoIcons.grip, size: 20, color: palette.text3),
              ),
            ),
          ),
        ),
      ],
    );
  }
}

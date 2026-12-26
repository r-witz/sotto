import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart';

import 'beat.dart';
import 'device.dart';
import 'first_scan.dart';
import 'looks.dart';
import 'sources.dart';

/// The library as the interface sees it: the binding, plus what many widgets watch at the same time.
///
/// There is no second copy of the state. A widget asks the library while it builds, and [Ask] builds it again when an event says that the answer may
/// have changed.
final class Music {
  Music(this.sotto, {this.device = const Device()}) {
    _hearing = sotto.events.listen(_hear);
    _life = AppLifecycleListener(onHide: _hide, onShow: _show);
    beat = Beat(visible, player: player);
    _look = Timer(const Duration(seconds: 3), _lookForMusic); // after the first pages, which need the disk too
  }

  final Sotto sotto;
  final Device device;
  late final StreamSubscription<Event> _hearing;
  late final AppLifecycleListener _life;

  /// The state of the player, and the track it plays.
  late final player = ValueNotifier<PlayerState>(sotto.player);
  late final track = ValueNotifier<Track?>(_track());

  /// Goes up when another source is in use. Every id and list from before is invalid then, so the whole interface starts again.
  final source = ValueNotifier<int>(0);

  /// Whether the server is out of reach. The library says so only after some seconds, as a connection that is lost for a moment is nobody's concern.
  late final away = ValueNotifier<bool>(_isAway);
  bool get _isAway => switch (sotto.source) {
    Source(type: SourceType.none || SourceType.local) => false,
    Source(:final connected) => !connected,
  };

  /// Whether a track can be played now. A page may have read [track] before it was downloaded, so this asks again.
  bool reaches(Track track) => !away.value || (sotto.track(track.id)?.here ?? false);

  /// Whether there is music to show yet.
  late final stock = FirstScan(sotto);

  /// Whether the app can be seen. Nothing may tick while it cannot.
  final visible = ValueNotifier<bool>(true);

  /// The colours of covers.
  late final looks = Looks(sotto);

  /// The theme that the user chose: 'dark', 'light', or '' for that of the phone.
  late final theme = ValueNotifier<String>(sotto.note('theme'));
  void setTheme(String to) {
    sotto.setNote('theme', to);
    theme.value = to;
  }

  /// Moves whatever moves while music plays.
  late final Beat beat;

  /// Moves whatever moves while the user waits.
  late final waiting = Beat(visible);

  /// Looks for new music soon after the start.
  late final Timer _look;

  /// When the app last looked for new music.
  final _looked = Stopwatch();

  /// Finds what was copied, changed or removed since. Nobody sees it, except for the new music.
  void _lookForMusic() {
    if (sotto.source.type == SourceType.none) return;
    _looked
      ..reset()
      ..start();
    sotto.scan();
  }

  void _hide() => visible.value = false;

  void _show() {
    visible.value = true;
    if (_looked.elapsed > const Duration(minutes: 15)) _lookForMusic();
  }

  Track? _track() => player.value.track == 0 ? null : sotto.track(player.value.track);

  void _hear(Event e) {
    switch (e.type) {
      case EventType.player || EventType.queue:
        player.value = sotto.player;
      case EventType.track:
        player.value = sotto.player;
        track.value = _track();
      case EventType.likes:
        track.value = _track();
      case EventType.library:
        stock.look();
        track.value = _track();
      case EventType.covers:
        looks.forget(e.id);
        track.value = _track();
      case EventType.scan:
        away.value = _isAway;
        stock.look();
      case EventType.source:
        // A source that was signed out leaves the others.
        if (sotto.source.type == SourceType.none) sotto.useKnown();
        away.value = _isAway;
        stock.startAgain();
        looks.forget(0);
        player.value = sotto.player;
        track.value = _track();
        source.value++;
      default:
    }
  }

  void close() {
    _look.cancel();
    unawaited(_hearing.cancel());
    _life.dispose();
    away.dispose();
    stock.dispose();
    beat.dispose();
    waiting.dispose();
    sotto.close();
  }

  static Music of(BuildContext context) => context.getInheritedWidgetOfExactType<MusicScope>()!.music;
}

/// Hands [Music] to everything below it.
class MusicScope extends InheritedWidget {
  const MusicScope({required this.music, required super.child, super.key});
  final Music music;
  @override
  bool updateShouldNotify(MusicScope old) => music != old.music;
}

/// Reads something from the library, and builds again when one of the events in [when] gives another answer.
///
/// With [about], events that name another id are ignored.
class Ask<T> extends StatefulWidget {
  const Ask({required this.when, required this.read, required this.builder, this.about, super.key});
  final Set<EventType> when;
  final int? about;
  final T Function(Sotto sotto) read;
  final Widget Function(BuildContext context, T answer) builder;

  @override
  State<Ask<T>> createState() => _AskState<T>();
}

class _AskState<T> extends State<Ask<T>> {
  late final Music _music = Music.of(context);
  late final Sotto _sotto = _music.sotto;
  late final StreamSubscription<Event> _events;
  late T _answer = widget.read(_sotto);
  bool _late = false;

  /// What the library could show when it was read last.
  late Stock _stock = _music.stock.value;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen(_hear);
  }

  void _hear(Event e) {
    // After a change of the source this widget goes away in the next frame, and must not read with its old id.
    if (e.type == EventType.source) return;
    // What the first scan finds joins the lists when it has ended.
    final found = e.type == EventType.scan && _late && !_music.stock.running;
    if (!found && !widget.when.contains(e.type)) return;
    if (e.type == EventType.library && _music.stock.running && _stock == Stock.music) {
      _late = true;
      return;
    }
    if (found) _late = false;
    _stock = _music.stock.value;
    final about = widget.about;
    if (!found && about != null && !e.isAbout(about)) return;
    final answer = widget.read(_sotto);
    if (answer != _answer) setState(() => _answer = answer);
  }

  @override
  void didUpdateWidget(Ask<T> old) {
    super.didUpdateWidget(old);
    _answer = widget.read(_sotto);
  }

  @override
  void dispose() {
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.builder(context, _answer);
}

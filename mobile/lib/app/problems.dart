import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart';

import '../music/music.dart';
import '../player/output_menu.dart';
import '../shared/texts.dart';
import '../sign_in/sign_in.dart';
import '../widgets/source_icon.dart';
import '../widgets/toast.dart';

/// Tells the user what went wrong, wherever they are in the app.
class Problems extends StatefulWidget {
  const Problems({required this.child, super.key});
  final Widget child;
  @override
  State<Problems> createState() => _ProblemsState();
}

class _ProblemsState extends State<Problems> {
  late final Music _music = Music.of(context);
  late final Sotto _sotto = _music.sotto;
  late final ToastsState _toasts = Toasts.of(context);
  late final StreamSubscription<Event> _events;

  /// Servers that have asked to sign in again. The user is told once per start.
  final _asked = <SourceType>{};

  /// When the user was last told that the server is gone. A queue that finds nothing it can play says so once, and a finger always gets an answer.
  final _sinceGone = Stopwatch();
  static const _once = Duration(seconds: 8);

  /// Runs while a track waits for a server that is out of reach.
  Timer? _stuck;

  /// Whether the user was told that downloads do not fit.
  bool _toldFull = false;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen(_hear);
    _music.away.addListener(_look);
    _music.player.addListener(_look);
  }

  void _hear(Event e) {
    switch (e.type) {
      case EventType.scan || EventType.source when _sotto.scanState.problem == Problem.signIn:
        _signIn();
      case EventType.downloads:
        _download();
      case EventType.problem when e.kind == Kind.track:
        _track(e.problem, _sotto.track(e.id)?.title ?? '');
      case EventType.problem:
        _other(e.problem);
      default:
    }
  }

  /// A track could not be played, and playback goes on with the next one.
  void _track(Problem problem, String title) {
    switch (problem) {
      case Problem.notFound:
        _toasts.problem(Texts.problemFileMissing(title));
      case Problem.badFile || Problem.notSupported:
        _toasts.problem(Texts.problemBadFile(title));
      case Problem.noConnection || Problem.server || Problem.notTrusted:
        _serverGone();
      case Problem.ok || Problem.badArgument || Problem.noMemory || Problem.notAllowed:
        _toasts.problem(Texts.messageTrackSkipped(title));
      case Problem.signIn || Problem.noSpace || Problem.noOutput || Problem.inUse:
        _other(problem);
    }
  }

  void _other(Problem problem) {
    switch (problem) {
      case Problem.signIn:
        _signIn();
      case Problem.noSpace:
        _toasts.problem(Texts.problemDiskFull);
      case Problem.noOutput:
        final name = _outputName;
        _toasts.problem(
          name.isEmpty ? Texts.problemNoOutputAny : Texts.problemNoOutput(name),
          action: Texts.problemChooseAnother,
          onAction: _sotto.outputs.length > 1 ? () => showOutputMenu(context) : null,
        );
      case Problem.inUse:
        _toasts.problem(Texts.problemOutputBusy(_outputName), action: Texts.problemTryAgain, onAction: () => _sotto.setPlaying(true));
      case Problem.noConnection || Problem.server || Problem.notTrusted:
        _serverGone();
      case Problem.noMemory:
        _toasts.problem(Texts.problemNoMemory);
      case Problem.ok || Problem.badArgument || Problem.notFound || Problem.notAllowed || Problem.badFile || Problem.notSupported:
        _toasts.problem(Texts.problemSomethingWrong);
    }
  }

  void _look() {
    if (_music.away.value && _music.player.value.waiting) {
      // The server may be back just now, which takes a moment to show.
      _stuck ??= Timer(const Duration(seconds: 2), _playWhatIsHere);
    } else {
      _stuck?.cancel();
      _stuck = null;
    }
  }

  /// Goes on with the next track of the queue that is on this device. Without one, playback pauses in its place.
  void _playWhatIsHere() {
    _stuck = null;
    final queue = _sotto.queue;
    for (var i = queue.current + 1; i < queue.tracks.length; i++) {
      if (queue.tracks[i].here) return _sotto.queueGo(queue.entries[i]);
    }
    _sotto.setPlaying(false);
    _sinceGone.stop();
    _serverGone();
  }

  void _download() {
    final full = _sotto.downloadState(Item.everything).problem == Problem.noSpace;
    if (full && !_toldFull) _toasts.problem(Texts.downloadNoSpace);
    _toldFull = full;
  }

  String get _outputName => _sotto.output?.name ?? '';

  void _serverGone() {
    if (_sinceGone.isRunning && _sinceGone.elapsed < _once) return;
    _sinceGone
      ..reset()
      ..start();
    _toasts.problem(Texts.problemServerGone(_sotto.source.type.title), action: Texts.problemTryAgain, onAction: _tryAgain);
  }

  void _tryAgain() {
    _sinceGone.stop();
    _sotto
      ..scan()
      ..setPlaying(true);
  }

  void _signIn() {
    final source = _sotto.source;
    if (source.type == SourceType.none || source.type == SourceType.local || !_asked.add(source.type)) return;
    _toasts.problem(
      Texts.problemSignInAgain(source.type.title),
      action: Texts.signInSignIn,
      onAction: () => showSignIn(context, source.type, address: source.address, user: source.user),
    );
  }

  @override
  void dispose() {
    _stuck?.cancel();
    _music.away.removeListener(_look);
    _music.player.removeListener(_look);
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.child;
}

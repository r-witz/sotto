import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart';

import '../music/music.dart';
import '../player/output_menu.dart';
import '../shared/texts.dart';
import '../sign_in/sign_in.dart';
import '../widgets/output_words.dart';
import '../widgets/server_gone.dart';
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

  /// Whether the user was told that the server is gone. Once is enough until something plays again.
  bool _toldGone = false;

  /// How many tracks in a row could not be played. The queue would go through all of them, however many there are.
  int _failed = 0;

  /// The place in the queue of the first of them.
  int? _firstFailed;

  /// Whether the user was told that downloads do not fit.
  bool _toldFull = false;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen(_hear);
    _music.player.addListener(_look);
  }

  void _hear(Event e) {
    switch (e.type) {
      case EventType.scan || EventType.source when _sotto.scanState.problem == Problem.signIn:
        _signIn();
      case EventType.downloads:
        _download();
      case EventType.problem when e.kind == Kind.track:
        _track(e.problem, e.id);
      case EventType.problem:
        _other(e.problem);
      default:
    }
  }

  /// A track could not be played, and playback goes on with the next one.
  void _track(Problem problem, int id) {
    // Then the library itself goes on with the next track that is on this device.
    if (problem == Problem.noConnection) return _serverGone();
    final title = _sotto.track(id)?.title ?? '';
    if (_failed == 0) _firstFailed = _entryBefore(id);
    if (++_failed == (problem == Problem.server || problem == Problem.notTrusted ? 2 : 10)) {
      _failed = 0;
      if (_firstFailed case final entry?) _sotto.queueGo(entry);
      _sotto.setPlaying(false);
      _toldGone = false;
    }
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

  /// The entry of a track that the queue has just left.
  int? _entryBefore(int track) {
    final queue = _sotto.queue;
    for (var i = queue.current; i >= 0; i--) {
      if (queue.tracks[i].id == track) return queue.entries[i];
    }
    return null;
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
          onAction: outputChoice(_sotto).isNotEmpty ? () => showOutputMenu(context) : null,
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
    final PlayerState(:playing, :waiting) = _music.player.value;
    if (!playing || waiting) return;
    _failed = 0;
    if (!_music.away.value) _toldGone = false;
  }

  void _download() {
    final full = _sotto.downloadState(Item.everything).problem == Problem.noSpace;
    if (full && !_toldFull) _toasts.problem(Texts.downloadNoSpace);
    _toldFull = full;
  }

  String get _outputName => outputChoice(_sotto).isEmpty ? '' : _sotto.output?.name ?? '';

  void _serverGone() {
    // When playback has stopped, somebody has just pressed something that cannot play, and gets an answer each time.
    if (_toldGone && _sotto.player.playing) return;
    _toldGone = true;
    showServerGone(context, () => _sotto.setPlaying(true));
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
    _music.player.removeListener(_look);
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.child;
}

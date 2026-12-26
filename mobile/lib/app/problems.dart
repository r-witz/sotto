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

  /// Whether the user knows that the server is gone. Once per loss is enough.
  bool _toldGone = false;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen(_hear);
    _music.away.addListener(_away);
  }

  void _away() {
    if (!_music.away.value) _toldGone = false;
  }

  void _hear(Event e) {
    switch (e.type) {
      case EventType.scan || EventType.source when _sotto.scanState.problem == Problem.signIn:
        _signIn();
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

  String get _outputName => _sotto.output?.name ?? '';

  void _serverGone() {
    if (_toldGone) return;
    _toldGone = true;
    _toasts.problem(Texts.problemServerGone(_sotto.source.type.title), action: Texts.problemTryAgain, onAction: _tryAgain);
  }

  void _tryAgain() {
    _toldGone = false;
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
    _music.away.removeListener(_away);
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.child;
}

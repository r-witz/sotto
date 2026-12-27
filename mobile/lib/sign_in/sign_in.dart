import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart';

import '../design/palette.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/layers.dart';
import '../widgets/source_icon.dart';
import 'code_view.dart';
import 'password_form.dart';

/// Lets the user sign in to a server, which then becomes the source. Closing the dialog cancels it.
///
/// [address] and [user] are filled in, for someone whom the server has signed out.
Future<void> showSignIn(BuildContext context, SourceType type, {String address = '', String user = ''}) => showDialogBox(
  context,
  title: Texts.signInTitle(type.title),
  builder: (context, close) => _SignIn(type: type, address: address, user: user, close: close),
);

class _SignIn extends StatefulWidget {
  const _SignIn({required this.type, required this.address, required this.user, required this.close});
  final SourceType type;
  final String address, user;
  final VoidCallback close;

  @override
  State<_SignIn> createState() => _SignInState();
}

class _SignInState extends State<_SignIn> {
  late final Sotto _sotto = Music.of(context).sotto;
  late final StreamSubscription<Event> _events;
  SignInState? _state; // null until something was asked of the server
  String _address = '';

  /// How often signing in has failed.
  int _failures = 0;

  @override
  void initState() {
    super.initState();
    _events = _sotto.events.listen((e) {
      if (e.type == EventType.signIn) _look();
    });
    if (widget.type == SourceType.plex) _ask();
  }

  void _ask({String address = '', String user = '', String password = ''}) {
    _address = address;
    _state = null;
    try {
      _sotto.signIn(widget.type, address: address, user: user, password: password);
      _look();
    } on SottoException catch (e) {
      setState(() {
        _state = (type: widget.type, running: false, problem: e.problem, code: '', link: '');
        _failures++;
      });
    }
  }

  void _look() {
    if (_state?.running == false && _state?.problem == Problem.ok) return; // it has worked, and the dialog is closing
    final now = _sotto.signInState;
    if (now.type != widget.type) return;
    final failed = !now.running && now.problem != Problem.ok;
    setState(() {
      if (failed && (_state?.running ?? true)) _failures++;
      _state = now;
    });
    if (now.running || failed) return;
    TextInput.finishAutofillContext(); // the password manager offers to keep it
    widget.close();
  }

  @override
  void dispose() {
    unawaited(_events.cancel());
    if (_state?.running ?? false) _sotto.cancelSignIn();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final state = _state, byCode = widget.type == SourceType.plex || (state != null && state.code.isNotEmpty);
    return SingleChildScrollView(
      padding: EdgeInsets.fromLTRB(sizes.dialogPadding, 0, sizes.dialogPadding, 16),
      child: byCode
          ? CodeView(
              type: widget.type,
              state: state,
              onAgain: () => _ask(address: _address),
            )
          : PasswordForm(
              type: widget.type,
              address: widget.address,
              user: widget.user,
              // Also while it closes after it has worked.
              waiting: state != null && (state.running || state.problem == Problem.ok),
              problem: state?.problem ?? Problem.ok,
              failures: _failures,
              onSignIn: (address, user, password) => _ask(address: address, user: user, password: password),
              onWithoutPassword: widget.type == SourceType.jellyfin ? (address) => _ask(address: address) : null,
            ),
    );
  }
}

/// What to say when signing in did not work.
String signInProblem(SourceType type, Problem problem) => switch (problem) {
  Problem.ok => '',
  Problem.signIn => type == SourceType.hifi ? Texts.problemWrongKey : Texts.problemWrongPassword,
  Problem.notFound || Problem.server || Problem.badArgument => Texts.problemNoServerThere,
  Problem.noConnection => Texts.problemServerGone(type.title),
  Problem.notTrusted => Texts.problemNotTrusted,
  Problem.noSpace => Texts.problemDiskFull,
  _ => Texts.problemSomethingWrong,
};

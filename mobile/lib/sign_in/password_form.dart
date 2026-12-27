import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Problem, SourceType;

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../shared/texts.dart';
import '../widgets/announce.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/text_edit.dart';
import '../widgets/words.dart';
import 'sign_in.dart';

/// Address, name and password of a server.
class PasswordForm extends StatefulWidget {
  const PasswordForm({
    required this.type,
    required this.address,
    required this.user,
    required this.waiting,
    required this.problem,
    required this.failures,
    required this.onSignIn,
    required this.onWithoutPassword,
    super.key,
  });
  final SourceType type;
  final String address, user;
  final bool waiting;

  /// Why it did not work the last time.
  final Problem problem;

  /// How often it has not worked.
  final int failures;
  final void Function(String address, String user, String password) onSignIn;

  /// null: this server has no such way.
  final void Function(String address)? onWithoutPassword;

  @override
  State<PasswordForm> createState() => _PasswordFormState();
}

class _PasswordFormState extends State<PasswordForm> {
  late final _address = TextEditingController(text: widget.address), _user = TextEditingController(text: widget.user), _password = TextEditingController();
  final _addressFocus = FocusNode(), _userFocus = FocusNode(), _passwordFocus = FocusNode();
  late final _anyFocus = Listenable.merge([_addressFocus, _userFocus, _passwordFocus]);
  bool _hidden = true;

  /// hifi-api knows no names, only keys.
  late final _named = widget.type != SourceType.hifi;
  late final _secret = _named ? Texts.signInPassword : Texts.signInKey;
  String _say = '';

  @override
  void didUpdateWidget(PasswordForm old) {
    super.didUpdateWidget(old);
    // It may fail so soon that this never knew of the waiting.
    if (widget.failures == old.failures) return;
    _say = signInProblem(widget.type, widget.problem);
    announce(context, _say, now: true);
    final wrong = widget.problem == Problem.signIn;
    if (wrong) _password.selection = TextSelection(baseOffset: 0, extentOffset: _password.text.length);
    // The fields can be changed again only after this frame.
    WidgetsBinding.instance.addPostFrameCallback((_) => (wrong ? _passwordFocus : _addressFocus).requestFocus());
  }

  void _changed(String _) {
    if (_say.isNotEmpty) setState(() => _say = '');
  }

  /// The address, or '' after saying that it is missing.
  String _givenAddress() {
    final address = _address.text.trim();
    if (address.isEmpty) {
      setState(() => _say = Texts.signInMissingAddress);
      announce(context, _say, now: true);
      _addressFocus.requestFocus();
    } else if (_say.isNotEmpty) {
      setState(() => _say = '');
    }
    return address;
  }

  void _signIn() {
    final address = _givenAddress();
    if (address.isNotEmpty) widget.onSignIn(address, _user.text.trim(), _password.text);
  }

  void _withoutPassword() {
    final address = _givenAddress();
    if (address.isNotEmpty) widget.onWithoutPassword!(address);
  }

  @override
  void dispose() {
    for (final text in [_address, _user, _password]) {
      text.dispose();
    }
    for (final focus in [_addressFocus, _userFocus, _passwordFocus]) {
      focus.dispose();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        ListenableBuilder(
          listenable: _anyFocus,
          builder: (context, _) => Panel(
            color: palette.card,
            radius: BorderRadius.circular(sizes.cardRadius),
            shadows: _addressFocus.hasFocus || _userFocus.hasFocus || _passwordFocus.hasFocus ? palette.shadowFieldFocus : palette.shadowCard,
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 2),
              child: AutofillGroup(
                onDisposeAction: AutofillContextAction.cancel,
                child: Column(children: _fields(palette)),
              ),
            ),
          ),
        ),
        ConstrainedBox(
          constraints: BoxConstraints(minHeight: sizes.dialogMessage),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 2, vertical: 10),
            child: Words(_say, types.dialogMessage, color: palette.danger),
          ),
        ),
        SolidButton(Texts.signInSignIn, waiting: widget.waiting, onTap: _signIn),
        if (widget.onWithoutPassword != null)
          Padding(
            padding: const EdgeInsets.only(top: 4),
            child: PlainButton(Texts.signInWithoutPassword, onTap: widget.waiting ? null : _withoutPassword),
          ),
      ],
    );
  }

  List<Widget> _fields(Palette palette) => [
    _FieldRow(
      label: Texts.signInAddress,
      focus: _addressFocus,
      child: TextEdit(
        text: _address,
        focus: _addressFocus,
        style: types.fieldRowText,
        label: Texts.signInAddress,
        hint: Texts.signInAddressExample,
        keyboard: TextInputType.url,
        action: TextInputAction.next,
        autofill: const [AutofillHints.url],
        readOnly: widget.waiting,
        autofocus: widget.address.isEmpty,
        onChanged: _changed,
        onDone: (_named ? _userFocus : _passwordFocus).requestFocus,
      ),
    ),
    SizedBox(
      height: 1,
      width: double.infinity,
      child: ColoredBox(color: palette.line),
    ),
    if (_named) ...[
      _FieldRow(
        label: Texts.signInUser,
        focus: _userFocus,
        child: TextEdit(
          text: _user,
          focus: _userFocus,
          style: types.fieldRowText,
          label: Texts.signInUser,
          action: TextInputAction.next,
          autofill: const [AutofillHints.username],
          readOnly: widget.waiting,
          onChanged: _changed,
          onDone: _passwordFocus.requestFocus,
        ),
      ),
      SizedBox(
        height: 1,
        width: double.infinity,
        child: ColoredBox(color: palette.line),
      ),
    ],
    _FieldRow(
      label: _secret,
      focus: _passwordFocus,
      end: Transform.translate(
        offset: const Offset(10, 0),
        child: IconPress(
          _hidden ? SottoIcons.eye : SottoIcons.eyeOff,
          label: _hidden ? Texts.signInShowPassword : Texts.signInHidePassword,
          color: palette.text3,
          onTap: () => setState(() => _hidden = !_hidden),
        ),
      ),
      child: TextEdit(
        text: _password,
        focus: _passwordFocus,
        style: types.fieldRowText,
        label: _secret,
        keyboard: TextInputType.visiblePassword,
        autofill: const [AutofillHints.password],
        obscure: _hidden,
        readOnly: widget.waiting,
        autofocus: widget.address.isNotEmpty,
        onChanged: _changed,
        onDone: _signIn,
      ),
    ),
  ];
}

class _FieldRow extends StatelessWidget {
  const _FieldRow({required this.label, required this.focus, required this.child, this.end});
  final String label;
  final FocusNode focus;
  final Widget child;
  final Widget? end;

  @override
  Widget build(BuildContext context) {
    final name = ExcludeSemantics(child: Words(label, types.fieldRowLabel, color: focus.hasFocus ? context.palette.text : context.palette.text2));
    final field = Row(
      children: [
        Expanded(child: child),
        ?end,
      ],
    );
    return GestureDetector(
      behavior: HitTestBehavior.opaque,
      excludeFromSemantics: true,
      onTap: focus.requestFocus,
      child: ConstrainedBox(
        constraints: BoxConstraints(minHeight: sizes.fieldRow),
        // Large text leaves no room for an address beside its label.
        child: MediaQuery.textScalerOf(context).scale(1) > 1.3
            ? Padding(
                padding: const EdgeInsets.symmetric(vertical: 8),
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [name, field]),
              )
            : Row(
                children: [
                  SizedBox(width: MediaQuery.textScalerOf(context).scale(sizes.fieldRowLabel), child: name),
                  const SizedBox(width: 12),
                  Expanded(child: field),
                ],
              ),
      ),
    );
  }
}

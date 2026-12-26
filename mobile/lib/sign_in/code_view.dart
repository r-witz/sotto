import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Problem, SignInState, SourceType;

import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/bars.dart';
import '../widgets/buttons.dart';
import '../widgets/press.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';
import 'sign_in.dart';

/// A code that the user enters elsewhere, to sign in without a password.
class CodeView extends StatelessWidget {
  const CodeView({required this.type, required this.state, required this.onAgain, super.key});
  final SourceType type;
  final SignInState? state;

  /// Asks for a new code, when the old one has expired.
  final VoidCallback onAgain;

  /// Where Plex takes the code.
  static const _plex = 'plex.tv/link';

  @override
  Widget build(BuildContext context) {
    final palette = context.palette,
        code = state?.code ?? '',
        link = state?.link ?? '',
        running = state?.running ?? true,
        failed = !running && state!.problem != Problem.ok;
    final where = type == SourceType.plex ? Texts.signInCodeDetail(_plex) : Texts.signInJellyfinCodeDetail;
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.only(top: 10, bottom: 4),
          child: Center(
            child: Press(
              onTap: code.isEmpty || failed ? null : () => _copy(context, code),
              label: code.isEmpty ? Texts.playerWaiting : '${Texts.signInCodeHeading}: ${code.split('').join(' ')}',
              hint: Texts.signInCopyCode,
              radius: BorderRadius.circular(sizes.codeRadius),
              child: Opacity(
                opacity: failed ? Effects.offOpacity : 1,
                child: FittedBox(
                  fit: BoxFit.scaleDown,
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    spacing: sizes.codeGap,
                    children: [
                      for (final c in code.isEmpty ? const ['', '', '', ''] : code.split(''))
                        Panel(
                          color: palette.card,
                          radius: BorderRadius.circular(sizes.codeRadius),
                          shadows: palette.shadowCard,
                          child: SizedBox(
                            width: sizes.codeWidth,
                            height: sizes.codeHeight,
                            child: Center(child: Words(c, types.code, color: palette.text, largest: 1.3)),
                          ),
                        ),
                    ],
                  ),
                ),
              ),
            ),
          ),
        ),
        Padding(
          padding: const EdgeInsets.only(top: 12, bottom: 18),
          child: failed && state!.problem != Problem.signIn
              ? Words(signInProblem(type, state!.problem), types.body, color: palette.danger, align: TextAlign.center)
              : Words(where, types.body, color: palette.text2, align: TextAlign.center),
        ),
        if (failed)
          SolidButton(Texts.signInTryAgain, onTap: onAgain)
        else if (link.isNotEmpty && type == SourceType.plex)
          SolidButton(Texts.signInOpenPlex, onTap: () => _open(context, link, code)),
        SizedBox(
          height: failed ? 0 : sizes.iconButton,
          child: Row(
            mainAxisAlignment: MainAxisAlignment.center,
            spacing: 10,
            children: [
              Bars.waiting(size: 14, color: palette.text2),
              Flexible(
                child: Words.line(
                  type == SourceType.plex ? Texts.signInWaitingForPlex : Texts.signInWaitingForJellyfin,
                  types.textButton,
                  color: palette.text2,
                ),
              ),
            ],
          ),
        ),
      ],
    );
  }

  static void _copy(BuildContext context, String code) {
    unawaited(Clipboard.setData(ClipboardData(text: code)));
    Toasts.of(context).show(Texts.signInCodeCopied);
  }

  static Future<void> _open(BuildContext context, String link, String code) async {
    final opened = await Music.of(context).device.open(link);
    // Without a browser the code has to be entered on another device.
    if (!opened && context.mounted) _copy(context, code);
  }
}

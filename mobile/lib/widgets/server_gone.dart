import 'package:flutter/widgets.dart';

import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import 'source_icon.dart';
import 'toast.dart';

/// Says that the server is out of reach. [again] is what the user wanted, for another try.
void showServerGone(BuildContext context, VoidCallback again) {
  final sotto = Music.of(context).sotto;
  Toasts.of(context).problem(
    Texts.problemServerGone(sotto.source.type.title),
    action: Texts.problemTryAgain,
    onAction: () {
      sotto.scan();
      again();
    },
  );
}

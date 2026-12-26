import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SottoException;

import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/toast.dart';

/// Lets the user choose a folder and adds it to the local files. Returns whether one was added.
Future<bool> chooseFolder(BuildContext context) async {
  final music = Music.of(context), toast = Toasts.of(context);
  try {
    final folder = await music.device.pickFolder();
    if (folder == null) return false;
    music.sotto.addFolder(folder);
    return true;
  } on SottoException {
    toast.problem(Texts.problemFolderNotAllowed);
  } on PlatformException {
    // The phone has no picker, or it gave no access.
    toast.problem(Texts.problemFolderNotAllowed);
  }
  return false;
}

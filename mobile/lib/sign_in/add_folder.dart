import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SottoException, SourceType;

import '../music/folder.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/buttons.dart';
import '../widgets/toast.dart';

/// Lets the user choose a folder and adds it to the local files. Returns whether one was added.
Future<bool> chooseFolder(BuildContext context) => _add(context, Music.of(context).device.pickFolder);

/// Adds all music of the device to the local files, after the phone has asked the user. Returns whether the app may read it.
Future<bool> addAllMusic(BuildContext context) async {
  final toast = Toasts.of(context);
  var refused = false;
  final added = await _add(context, () async {
    final folder = await Music.of(context).device.askForAllMusic();
    refused = folder == null;
    return folder;
  });
  // A phone that was refused twice does not ask any more, and then nothing would happen.
  if (refused) toast.problem(Texts.folderAllowInSettings);
  return added;
}

Future<bool> _add(BuildContext context, Future<String?> Function() ask) async {
  final sotto = Music.of(context).sotto, toast = Toasts.of(context);
  try {
    final folder = await ask();
    if (folder == null) return false;
    // All music contains every folder, so with both each track would be there twice.
    for (final other in sotto.folders) {
      if (other != folder && (other == Folder.everything || folder == Folder.everything)) sotto.removeFolder(other);
    }
    sotto.addFolder(folder);
    // It may have been there without the access that the user has just given.
    if (sotto.source.type == SourceType.local) sotto.scan();
    return true;
  } on SottoException {
    toast.problem(Texts.problemFolderNotAllowed);
  } on PlatformException {
    // The phone has no picker, or it gave no access.
    toast.problem(Texts.problemFolderNotAllowed);
  }
  return false;
}

/// The ways to local files: all music where the phone has a way to it, and a folder.
class AddMusicButtons extends StatelessWidget {
  const AddMusicButtons({this.onAdded, super.key});
  final VoidCallback? onAdded;

  Future<void> _try(Future<bool> added) async {
    if (await added) onAdded?.call();
  }

  @override
  Widget build(BuildContext context) {
    final music = Music.of(context);
    void choose() => unawaited(_try(chooseFolder(context)));
    if (!music.device.hasAllMusic || music.sotto.folders.contains(Folder.everything)) return SolidButton(Texts.welcomeChooseFolder, onTap: choose);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        SolidButton(Texts.folderAllMusic, onTap: () => unawaited(_try(addAllMusic(context)))),
        const SizedBox(height: 6),
        PlainButton(Texts.welcomeChooseFolder, onTap: choose),
      ],
    );
  }
}

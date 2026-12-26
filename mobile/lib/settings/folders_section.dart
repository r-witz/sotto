import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Problem;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/folder.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../sign_in/add_folder.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/middle_cut.dart';
import '../widgets/press.dart';
import '../widgets/rows.dart';
import '../widgets/source_icon.dart';
import '../widgets/toast.dart';
import '../widgets/words.dart';
import 'scan_head.dart';
import 'section.dart';

/// The folders of the local files.
class FoldersSection extends StatefulWidget {
  const FoldersSection({super.key});
  @override
  State<FoldersSection> createState() => _FoldersSectionState();
}

class _FoldersSectionState extends State<FoldersSection> {
  /// Folders that the user has removed, but the library has not yet. Then taking it back loses nothing and reads nothing again.
  final _removed = <String>{};

  void _remove(Folder folder) {
    final sotto = Music.of(context).sotto;
    setState(() => _removed.add(folder.key));
    Toasts.of(context).later(
      Texts.messageFolderRemoved(folder.name),
      undo: () {
        if (mounted) setState(() => _removed.remove(folder.key));
      },
      then: () => sotto.removeFolder(folder.key),
    );
  }

  @override
  Widget build(BuildContext context) => SettingsSection(
    title: Texts.folderTitle,
    gap: 28,
    child: Ask(
      when: const {EventType.scan, EventType.library},
      read: (sotto) => (
        folders: [
          for (final folder in sotto.folders)
            if (!_removed.contains(folder)) Folder(folder),
        ],
        problem: sotto.scanState.running ? Problem.ok : sotto.scanState.problem,
        unreadable: sotto.scanState.unreadable,
      ),
      builder: (context, now) => RowCard(
        height: sizes.sourceRow,
        head: const ScanHead(),
        rows: [
          for (final folder in now.folders)
            _FolderRow(
              folder: folder,
              problem: folder.isMissing
                  ? Texts.folderNotFound
                  : switch (now.problem) {
                      // Which one it is the library does not say, so this is only certain when there is one.
                      Problem.notFound when now.folders.length == 1 => Texts.folderNotFound,
                      Problem.notAllowed when now.folders.length == 1 => Texts.folderNotAllowed,
                      _ => '',
                    },
              onRemove: () => _remove(folder),
            ),
          if (now.folders.any((folder) => folder.isEverything)) ...[
            if (now.problem == Problem.notAllowed) _AddRow(Texts.folderAllowAccess, onTap: () => addAllMusic(context)),
          ] else ...[
            _AddRow(Texts.folderAdd, onTap: () => chooseFolder(context)),
            if (Music.of(context).device.hasAllMusic) _AddRow(Texts.folderAllMusic, onTap: () => addAllMusic(context)),
          ],
          if (now.unreadable > 0) UnreadableRow(now.unreadable),
        ],
      ),
    ),
  );
}

class _AddRow extends StatelessWidget {
  const _AddRow(this.title, {required this.onTap});
  final String title;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Press(
    onTap: onTap,
    radius: BorderRadius.circular(sizes.menuItemRadius),
    child: CardRow(icon: const IconTile.empty(SottoIcons.plus), title: title),
  );
}

class _FolderRow extends StatelessWidget {
  const _FolderRow({required this.folder, required this.problem, required this.onRemove});
  final Folder folder;
  final String problem;
  final VoidCallback onRemove;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.symmetric(vertical: 8),
    child: Row(
      children: [
        const IconTile(SottoIcons.folder),
        const SizedBox(width: 14),
        Expanded(
          child: MergeSemantics(
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Words(folder.name, types.settingRow, color: context.palette.text, lines: 2),
                if (problem.isNotEmpty)
                  Words.line(problem, types.settingDetail, color: context.palette.danger)
                else if (!folder.isEverything)
                  MiddleCut(folder.path, types.settingDetail, color: context.palette.text2),
              ],
            ),
          ),
        ),
        const SizedBox(width: 6),
        Transform.translate(
          offset: const Offset(8, 0),
          child: IconPress(SottoIcons.close, label: Texts.folderRemove(folder.name), size: 40, iconSize: 17, color: context.palette.text3, onTap: onRemove),
        ),
      ],
    ),
  );
}

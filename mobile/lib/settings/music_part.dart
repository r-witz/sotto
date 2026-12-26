import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Problem, SottoException, SourceType;

import '../design/palette.dart';
import '../music/folder.dart';
import '../music/music.dart';
import '../music/sources.dart';
import '../shared/texts.dart';
import '../sign_in/add_folder.dart';
import '../sign_in/sign_in.dart';
import '../widgets/rows.dart';
import '../widgets/source_icon.dart';
import 'folders_section.dart';
import 'section.dart';
import 'server_section.dart';

/// Where the music comes from.
class MusicPart extends StatelessWidget {
  const MusicPart({super.key});

  static Future<void> _choose(BuildContext context, SourceType type) async {
    final music = Music.of(context), sotto = music.sotto, source = sotto.source;
    if (source.type == type) {
      if (type != SourceType.local && sotto.scanState.problem == Problem.signIn) await showSignIn(context, type, address: source.address, user: source.user);
      return;
    }
    // With two ways to local music the user finds both below, once it is chosen.
    if (type == SourceType.local && sotto.folders.isEmpty && !music.device.hasAllMusic && !await chooseFolder(context)) return;
    try {
      sotto.use(type);
    } on SottoException {
      if (context.mounted) await showSignIn(context, type);
    }
  }

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.scan, EventType.signIn, EventType.library},
    read: (sotto) => (
      type: sotto.source.type,
      folders: sotto.folders.length,
      everything: sotto.folders.contains(Folder.everything),
      addresses: [for (final type in allSources) type == SourceType.local ? '' : hostOf(sotto.known(type)?.address ?? '')].join('\n'),
    ),
    builder: (context, now) {
      final addresses = now.addresses.split('\n');
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          SettingsSection(
            title: Texts.settingsYourMusic,
            gap: 0,
            child: RowCard(
              height: sizes.sourceRow,
              rows: [
                for (final (i, type) in allSources.indexed)
                  ChoiceRow(
                    title: type.title,
                    detail: type == SourceType.local
                        ? (now.folders == 0 || now.everything ? Texts.outputThisPhone : Texts.sourceFolders(now.folders))
                        : (addresses[i].isEmpty ? Texts.sourceYourOwnServer : addresses[i]),
                    icon: IconTile(type.icon),
                    chosen: type == now.type,
                    onTap: () => _choose(context, type),
                  ),
              ],
            ),
          ),
          if (now.type == SourceType.local) const FoldersSection() else const ServerSection(),
        ],
      );
    },
  );
}

/// The part of an address that says which server it is.
String hostOf(String address) {
  final uri = Uri.tryParse(address);
  if (uri == null || uri.host.isEmpty) return address;
  return '${uri.hasPort ? '${uri.host}:${uri.port}' : uri.host}${uri.path == '/' ? '' : uri.path}';
}

import 'dart:async';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Item, Problem, Source, SourceType;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../sign_in/sign_in.dart';
import '../widgets/buttons.dart';
import '../widgets/glyph.dart';
import '../widgets/layers.dart';
import '../widgets/rows.dart';
import '../widgets/source_icon.dart';
import '../widgets/words.dart';
import 'music_part.dart' show hostOf;
import 'scan_head.dart';
import 'section.dart';

/// The server in use, and who is signed in.
class ServerSection extends StatelessWidget {
  const ServerSection({super.key});

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.scan, EventType.signIn, EventType.downloads},
    read: (sotto) => (
      source: sotto.source,
      signedOut: sotto.scanState.problem == Problem.signIn,
      unreadable: sotto.scanState.unreadable,
      downloads: sotto.downloadState(Item.everything),
    ),
    builder: (context, now) => now.source.type == SourceType.none
        ? const SizedBox()
        : SettingsSection(
            title: now.source.type.title,
            gap: 28,
            child: ValueListenableBuilder(
              valueListenable: Music.of(context).away,
              builder: (context, away, _) => RowCard(
                height: sizes.sourceRow,
                head: const ScanHead(),
                rows: [
                  CardRow(
                    icon: const IconTile(SottoIcons.artist),
                    title: now.source.user.isEmpty ? now.source.name : now.source.user,
                    detail: now.signedOut
                        ? Texts.sourceSignInAgain
                        : away
                        ? Texts.sourceNoConnection
                        : hostOf(now.source.address),
                    danger: now.signedOut || away,
                    end: now.signedOut
                        ? SmallButton(
                            Texts.signInSignIn,
                            onTap: () => showSignIn(context, now.source.type, address: now.source.address, user: now.source.user),
                          )
                        : SmallButton(Texts.signInSignOut, onTap: () => _signOut(context, now.source)),
                  ),
                  if (now.downloads.tracks > 0)
                    CardRow(
                      icon: const IconTile(SottoIcons.download),
                      title: Texts.downloadTitle,
                      detail: switch (now.downloads.problem) {
                        Problem.noSpace => Texts.downloadNoSpace,
                        _ when now.downloads.waiting => Texts.downloadWaiting,
                        Problem.ok => Texts.downloadProgress(now.downloads.done, now.downloads.tracks),
                        _ when now.downloads.running => Texts.downloadProgress(now.downloads.done, now.downloads.tracks),
                        _ => Texts.downloadFailed,
                      },
                      danger: now.downloads.problem != Problem.ok,
                    ),
                  if (now.unreadable > 0) UnreadableRow(now.unreadable),
                ],
              ),
            ),
          ),
  );

  static void _signOut(BuildContext context, Source source) {
    final sotto = Music.of(context).sotto;
    unawaited(
      showDialogBox(
        context,
        title: Texts.signInSignOutQuestion(source.type.title),
        builder: (context, close) => SingleChildScrollView(
          padding: EdgeInsets.fromLTRB(sizes.dialogPadding, 0, sizes.dialogPadding, 16),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Words(source.type == SourceType.hifi ? Texts.signInSignOutDetailHere : Texts.signInSignOutDetail, types.body, color: context.palette.text2),
              const SizedBox(height: 20),
              Row(
                spacing: 10,
                children: [
                  Expanded(child: SolidButton(Texts.signInCancel, quiet: true, onTap: close)),
                  Expanded(
                    child: SolidButton(
                      Texts.signInSignOut,
                      onTap: () {
                        close();
                        sotto.signOut(source.type);
                      },
                    ),
                  ),
                ],
              ),
            ],
          ),
        ),
      ),
    );
  }
}

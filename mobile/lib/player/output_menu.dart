import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Output, PathStep, SoundPath, Sotto, Track;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../settings/equaliser.dart' show equaliserName;
import '../settings/sound_part.dart' show useOutput;
import '../shared/format.dart';
import '../shared/texts.dart';
import '../widgets/glyph.dart';
import '../widgets/layers.dart';
import '../widgets/output_words.dart';
import '../widgets/press.dart';
import '../widgets/source_icon.dart';
import '../widgets/words.dart';
import '../widgets/heading.dart';

/// Shows what happens to the sound on its way to the output, and lets the user choose another one where there is a choice.
Future<void> showOutputMenu(BuildContext context) => showSheet(
  context,
  (context, close) => Ask(
    when: const {EventType.outputs, EventType.player, EventType.track},
    read: (sotto) => (choice: outputChoice(sotto), output: sotto.output, path: sotto.player.track == 0 ? null : sotto.path),
    builder: (context, now) => SingleChildScrollView(
      child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          if (now.path case final path?) _Path(path: path, output: now.output, name: now.choice.isEmpty ? Texts.outputYourPhone : now.output?.name ?? ''),
          if (now.choice.isNotEmpty) ...[
            Padding(
              padding: const EdgeInsets.fromLTRB(10, 8, 10, 4),
              child: Heading(2, child: Words(Texts.outputThisPhone, types.menuHeading, color: context.palette.text2)),
            ),
            for (final output in now.choice)
              _OutputRow(
                output: output,
                chosen: output.id == now.output?.id,
                onTap: () {
                  close();
                  useOutput(Music.of(context).sotto, output);
                },
              ),
          ],
        ],
      ),
    ),
  ),
);

class _OutputRow extends StatelessWidget {
  const _OutputRow({required this.output, required this.chosen, required this.onTap});
  final Output output;
  final bool chosen;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Press(
      onTap: onTap,
      selected: chosen,
      highlight: palette.fill,
      radius: BorderRadius.circular(sizes.menuItemRadius),
      child: ConstrainedBox(
        constraints: BoxConstraints(minHeight: sizes.menuItem),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 8),
          child: Row(
            spacing: 16,
            children: [
              Glyph(output.icon, size: sizes.menuItemIcon, color: palette.text2),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Words(output.title, types.menuItem, color: palette.text, lines: 2),
                    if (output.detail.isNotEmpty) Words(output.detail, types.menuItemDetail, color: output.present ? palette.text2 : palette.danger, lines: 2),
                  ],
                ),
              ),
              if (chosen) Glyph(SottoIcons.check, size: sizes.menuItemIcon, color: palette.text),
            ],
          ),
        ),
      ),
    );
  }
}

/// What changes the sound, in the order in which it happens.
class _Path extends StatelessWidget {
  const _Path({required this.path, required this.output, required this.name});
  final SoundPath path;
  final Output? output;

  /// What the output is called.
  final String name;

  /// In one sentence: the title, and what it means.
  (String, String) get _verdict {
    final steps = path.steps.difference(const {PathStep.dop});
    bool any(Set<PathStep> of) => steps.intersection(of).isNotEmpty;
    if (path.exact) return (Texts.pathOriginal, Texts.pathOriginalDetail);
    if (steps.difference(const {PathStep.lossy}).isEmpty) return (Texts.pathAsItIs, Texts.pathAsItIsDetail);
    if (steps.difference(const {PathStep.lossy, PathStep.notKnown}).isEmpty) return (Texts.pathNotKnown, Texts.pathNotKnownDetail);
    return (
      Texts.pathChanged,
      any(const {PathStep.converted})
          ? Texts.pathChangedByServer
          : any(const {PathStep.damaged})
          ? Texts.pathChangedByDamage
          : any(const {PathStep.volume, PathStep.sameVolume, PathStep.equaliser, PathStep.crossfade})
          ? Texts.pathChangedBySettings
          : any(const {PathStep.resampled, PathStep.channels, PathStep.fewerBits, PathStep.fromDsd})
          ? Texts.pathChangedByOutput
          : Texts.pathChangedBySystem,
    );
  }

  static String _channels(int n) => switch (n) {
    1 => Texts.pathMono,
    2 => Texts.pathStereo,
    _ => Texts.pathChannelCount(n),
  };

  List<(String, String)> _steps(Sotto sotto) {
    final file = path.file, way = Format.bitsAndRate(path.bits, path.rate);
    return [
      (Texts.pathFrom(sotto.source.type.title), longQualityOf(file)),
      for (final step in const [
        PathStep.converted,
        PathStep.damaged,
        PathStep.fromDsd,
        PathStep.dsdRefused,
        PathStep.dop,
        PathStep.sameVolume,
        PathStep.equaliser,
        PathStep.crossfade,
        PathStep.volume,
        PathStep.resampled,
        PathStep.channels,
        PathStep.fewerBits,
        PathStep.mixer,
        PathStep.notKnown,
      ])
        if (path.steps.contains(step))
          switch (step) {
            PathStep.converted => (Texts.pathSmallerCopy, Texts.pathSmallerCopyDetail),
            PathStep.damaged => (Texts.pathDamaged, Texts.pathDamagedDetail),
            PathStep.fromDsd => (Texts.pathFromDsd, Texts.pathFromDsdDetail(way)),
            PathStep.dsdRefused => (Texts.pathDsdRefused, Texts.pathDsdRefusedDetail(name)),
            PathStep.dop => (Texts.pathDop, Texts.pathDopDetail),
            PathStep.sameVolume => (Texts.pathSameVolume, Texts.pathSameVolumeDetail),
            PathStep.equaliser => (Texts.pathEqualiser, equaliserName(sotto)),
            PathStep.crossfade => (Texts.pathCrossfade, Texts.settingsCrossfadeSeconds(sotto.sound.crossfade.inSeconds)),
            PathStep.volume => (Texts.pathVolume, Texts.pathVolumeDetail((sotto.player.volume * 100).round())),
            PathStep.resampled => (
              Texts.pathResampled(Texts.formatKilohertz(Format.kilohertz(path.rate))),
              Texts.pathResampledDetail(Texts.formatKilohertz(Format.kilohertz(file.rate))),
            ),
            PathStep.channels => (Texts.pathChannels(_channels(path.channels)), Texts.pathChannelsDetail(_channels(file.channels))),
            PathStep.fewerBits => (Texts.pathFewerBits(path.bits), Texts.pathFewerBitsDetail(file.bits)),
            PathStep.mixer => (Texts.pathMixer, Texts.pathMixerDetail),
            PathStep.notKnown => (Texts.pathSystemUnknown, Texts.pathSystemUnknownDetail),
            PathStep.lossy => throw StateError('The format of the file says so'),
          },
      if (output != null) (Texts.pathTo(name.isEmpty ? output!.title : name), way),
    ];
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette, steps = _steps(Music.of(context).sotto);
    final (title, detail) = _verdict;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 12, 6),
          child: Heading(1, child: Words(title, types.menuTitle, color: palette.text)),
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 14),
          child: Words(detail, types.menuText, color: palette.text2),
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 10, 6),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [for (final (i, step) in steps.indexed) _Step(title: step.$1, detail: step.$2, last: i == steps.length - 1)],
          ),
        ),
      ],
    );
  }
}

class _Step extends StatelessWidget {
  const _Step({required this.title, required this.detail, required this.last});
  final String title, detail;
  final bool last;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return MergeSemantics(
      child: CustomPaint(
        painter: _StepPainter(dot: context.accent.line, line: last ? null : palette.track),
        child: Padding(
          padding: const EdgeInsets.only(left: 30, bottom: 14),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Words(title, types.pathTitle, color: palette.text),
              if (detail.isNotEmpty) Words(detail, types.pathDetail, color: palette.text2),
            ],
          ),
        ),
      ),
    );
  }
}

/// A dot, and a line from it to the next one.
class _StepPainter extends CustomPainter {
  const _StepPainter({required this.dot, required this.line});
  final Color dot;
  final Color? line;

  @override
  void paint(Canvas canvas, Size size) {
    canvas.drawCircle(const Offset(5, 10), 5, Paint()..color = dot);
    if (line case final colour?) canvas.drawRect(Rect.fromLTRB(4, 18, 6, size.height + 3), Paint()..color = colour);
  }

  @override
  bool shouldRepaint(_StepPainter old) => dot != old.dot || line != old.line;
}

/// The format of what plays, in the middle above the position. It opens [showOutputMenu].
class QualityButton extends StatelessWidget {
  const QualityButton({required this.track, super.key});
  final Track track;

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.outputs},
    read: (sotto) => sotto.output,
    builder: (context, output) {
      final palette = context.palette, missing = output != null && !output.present, quality = qualityOf(track.format);
      final text = missing ? Texts.outputMissing : quality;
      return GestureDetector(
        // The finger gets more room than the eye sees.
        behavior: HitTestBehavior.opaque,
        excludeFromSemantics: true,
        onTap: () => showOutputMenu(context),
        child: Padding(
          padding: const EdgeInsets.fromLTRB(6, 10, 6, 0),
          child: Press(
            onTap: () => showOutputMenu(context),
            label: Texts.playerOutputNow(output?.title ?? '', text),
            highlight: palette.fill,
            radius: const BorderRadius.all(Radius.circular(8)),
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 9, vertical: 4),
              child: Words(text.isEmpty ? Texts.settingsSound : text, types.nowQuality, color: missing ? palette.danger : palette.text2),
            ),
          ),
        ),
      );
    },
  );
}

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show Dsd, EventType, Output, Sotto, SottoException, Sound;

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/output_words.dart';
import '../widgets/rows.dart';
import '../widgets/small_segments.dart';
import '../widgets/source_icon.dart';
import '../widgets/toggle.dart';
import '../widgets/words.dart';
import 'equaliser.dart';
import 'section.dart';

/// How the music sounds, and where.
class SoundPart extends StatelessWidget {
  const SoundPart({super.key});

  @override
  Widget build(BuildContext context) => Ask(
    when: const {EventType.outputs},
    read: (sotto) => (outputs: sotto.outputs, output: sotto.output, streams: sotto.source.canChooseQuality),
    builder: (context, now) {
      final output = now.output,
          choice = now.outputs.length > 1,
          parts = <Widget>[
            // With one output there is nothing to choose.
            if (choice) _PlayOn(outputs: now.outputs, output: output),
            if (output != null && output.canDirect) _Original(output),
            if (now.streams) const _Streaming(),
          ];
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (final (i, part) in parts.indexed)
            Padding(
              padding: EdgeInsets.only(top: i == 0 ? 0 : 30),
              child: part,
            ),
          Padding(
            padding: EdgeInsets.only(top: parts.isEmpty ? 0 : 28),
            // Every output has an equaliser of its own.
            child: SettingsSection(
              title: Texts.settingsEqualiser,
              detail: choice ? output?.title ?? '' : '',
              gap: 0,
              child: Equaliser(key: ValueKey(output?.id)),
            ),
          ),
          const _Between(),
        ],
      );
    },
  );
}

class _PlayOn extends StatelessWidget {
  const _PlayOn({required this.outputs, required this.output});
  final List<Output> outputs;
  final Output? output;

  @override
  Widget build(BuildContext context) => SettingsSection(
    title: Texts.settingsPlayOn,
    gap: 0,
    child: RowCard(
      height: sizes.sourceRow,
      head: const CardHead(Texts.outputThisPhone),
      rows: [
        for (final o in outputs)
          ChoiceRow(
            title: o.title,
            detail: o.detail,
            danger: !o.present,
            icon: IconTile(o.icon),
            chosen: o.id == output?.id,
            onTap: () => useOutput(Music.of(context).sotto, o),
          ),
      ],
    ),
  );
}

/// Plays on another output. One that has just gone cannot be used, and the list will say so.
void useOutput(Sotto sotto, Output output) {
  try {
    sotto.useOutput(output.id);
  } on SottoException {
    return;
  }
}

/// Asks for the settings of the sound, and changes them.
class _WithSound extends StatefulWidget {
  const _WithSound({required this.builder});
  final Widget Function(BuildContext context, Sound sound, ValueChanged<Sound> change) builder;
  @override
  State<_WithSound> createState() => _WithSoundState();
}

class _WithSoundState extends State<_WithSound> {
  late final _sotto = Music.of(context).sotto;

  @override
  Widget build(BuildContext context) => widget.builder(context, _sotto.sound, (to) => setState(() => _sotto.sound = to));
}

extension on Sound {
  Sound but({bool? sameVolume, Duration? crossfade, int? quality, int? qualityMobile, bool? direct}) => (
    sameVolume: sameVolume ?? this.sameVolume,
    crossfade: crossfade ?? this.crossfade,
    quality: quality ?? this.quality,
    qualityMobile: qualityMobile ?? this.qualityMobile,
    direct: direct ?? this.direct,
  );
}

class _Original extends StatefulWidget {
  const _Original(this.output);
  final Output output;
  @override
  State<_Original> createState() => _OriginalState();
}

class _OriginalState extends State<_Original> {
  @override
  Widget build(BuildContext context) {
    final sotto = Music.of(context).sotto, id = widget.output.id;
    return SettingsSection(
      title: Texts.settingsOriginalQuality,
      gap: 0,
      child: _WithSound(
        builder: (context, sound, change) => RowCard(
          rows: [
            _Switch(
              title: Texts.settingsDirect(widget.output.title),
              detail: Texts.settingsDirectDetail,
              on: sound.direct,
              onChanged: (on) => change(sound.but(direct: on)),
            ),
            if (sound.direct)
              _Switch(
                title: Texts.settingsDsd,
                detail: Texts.settingsDsdDetail,
                on: sotto.dsd(id) == Dsd.dop,
                onChanged: (on) => setState(() => sotto.setDsd(id, on ? Dsd.dop : Dsd.convert)),
              ),
          ],
        ),
      ),
    );
  }
}

class _Streaming extends StatelessWidget {
  const _Streaming();

  /// The highest kbps of each choice. 0 is the file as it is.
  static const _most = [0, 320, 128];
  static const _names = [Texts.settingsQualityBest, Texts.settingsQualityGood, Texts.settingsQualitySmall];

  @override
  Widget build(BuildContext context) => SettingsSection(
    title: Texts.settingsStreamingQuality,
    gap: 0,
    child: _WithSound(
      builder: (context, sound, change) => RowCard(
        rows: [
          _Choice(
            title: Texts.settingsOnWifi,
            names: _names,
            chosen: _most.indexOf(sound.quality),
            onChoose: (i) => change(sound.but(quality: _most[i])),
          ),
          _Choice(
            title: Texts.settingsOnMobileData,
            names: _names,
            chosen: _most.indexOf(sound.qualityMobile),
            onChoose: (i) => change(sound.but(qualityMobile: _most[i])),
          ),
        ],
      ),
    ),
  );
}

class _Between extends StatelessWidget {
  const _Between();
  static const _seconds = [0, 3, 6, 12];

  @override
  Widget build(BuildContext context) => SettingsSection(
    title: Texts.settingsBetweenTracks,
    child: _WithSound(
      builder: (context, sound, change) => RowCard(
        rows: [
          _Switch(
            title: Texts.settingsSameVolume,
            on: sound.sameVolume,
            onChanged: (on) => change(sound.but(sameVolume: on)),
          ),
          _Choice(
            title: Texts.settingsCrossfade,
            names: [for (final s in _seconds) s == 0 ? Texts.settingsCrossfadeOff : Texts.settingsCrossfadeSeconds(s)],
            chosen: _seconds.indexOf(sound.crossfade.inSeconds),
            onChoose: (i) => change(sound.but(crossfade: Duration(seconds: _seconds[i]))),
          ),
        ],
      ),
    ),
  );
}

class _Switch extends StatelessWidget {
  const _Switch({required this.title, required this.on, required this.onChanged, this.detail = ''});
  final String title, detail;
  final bool on;
  final ValueChanged<bool> onChanged;

  @override
  Widget build(BuildContext context) => CardRow(
    title: title,
    detail: detail,
    end: Toggle(on: on, label: title, onChanged: onChanged),
  );
}

class _Choice extends StatelessWidget {
  const _Choice({required this.title, required this.names, required this.chosen, required this.onChoose});
  final String title;
  final List<String> names;
  final int chosen;
  final ValueChanged<int> onChoose;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.symmetric(vertical: 8),
    child: Align(
      alignment: Alignment.centerLeft,
      child: SizedBox(
        width: double.infinity,
        // Below the title when the text is so large that both do not fit beside each other.
        child: Wrap(
          alignment: WrapAlignment.spaceBetween,
          crossAxisAlignment: WrapCrossAlignment.center,
          spacing: 12,
          runSpacing: 8,
          children: [
            ExcludeSemantics(child: Words(title, types.settingRow, color: context.palette.text)),
            SmallSegments(names: names, chosen: chosen, onChoose: onChoose, label: title),
          ],
        ),
      ),
    ),
  );
}

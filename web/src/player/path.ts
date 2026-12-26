// What happens to the sound between the file and the speakers, in words.
import { Path, Source, type PathState } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { longFormat } from '$/app/names';
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { bitsAndRate, kilohertz } from '$/shared/format';
import * as text from '$/shared/texts';

export interface Step { title: string; detail: string }

/** A browser does not say what it plays on. */
export const outputName = (): string => (layout.phone ? text.outputThisPhone : text.outputThisComputer);

const sources = { [Source.NONE]: text.sourceLocal, [Source.LOCAL]: text.sourceLocal, [Source.NAVIDROME]: text.sourceNavidrome, [Source.JELLYFIN]: text.sourceJellyfin, [Source.PLEX]: text.sourcePlex };
const channels = (n: number) => (n === 1 ? text.pathMono : n === 2 ? text.pathStereo : text.pathChannelCount(n));
const hertz = (rate: number) => text.formatKilohertz(kilohertz(rate));

/** What the steps come to. */
function summary({ steps, exact }: PathState): [title: string, detail: string] {
  if (exact) return steps & Path.LOSSY ? [text.pathAsItIs, text.pathAsItIsDetail] : [text.pathOriginal, text.pathOriginalDetail];
  if (!(steps & ~(Path.NOT_KNOWN | Path.LOSSY))) return [text.pathNotKnown, text.pathNotKnownDetail];
  const why = steps & Path.CONVERTED ? text.pathChangedByServer
    : steps & Path.DAMAGED ? text.pathChangedByDamage
    : steps & (Path.SAME_VOLUME | Path.EQUALISER | Path.VOLUME | Path.CROSSFADE) ? text.pathChangedBySettings
    : steps & Path.MIXER ? text.pathChangedBySystem
    : text.pathChangedByOutput;
  return [text.pathChanged, why];
}

export function describe(path: PathState): Step & { steps: Step[] } {
  const { file, rate, bits, steps } = path, [title, detail] = summary(path);
  const possible: [step: number, title: string, detail: string][] = [
    [Path.CONVERTED, text.pathSmallerCopy, text.pathSmallerCopyDetail],
    [Path.DAMAGED, text.pathDamaged, text.pathDamagedDetail],
    [Path.FROM_DSD, text.pathFromDsd, text.pathFromDsdDetail(bitsAndRate(bits, rate))],
    [Path.SAME_VOLUME, text.pathSameVolume, text.pathSameVolumeDetail],
    [Path.EQUALISER, text.pathEqualiser, text.pathSameVolumeDetail],
    [Path.VOLUME, text.pathVolume, text.pathVolumeDetail(Math.round(player.volume * 100))],
    [Path.CROSSFADE, text.pathCrossfade, text.pathSameVolumeDetail],
    // The step from DSD already says at what rate it ends.
    [steps & Path.FROM_DSD ? 0 : Path.RESAMPLED, text.pathResampled(hertz(rate)), text.pathResampledDetail(hertz(file.rate))],
    [Path.CHANNELS, text.pathChannels(channels(path.channels)), text.pathChannelsDetail(channels(file.channels))],
    [Path.FEWER_BITS, text.pathFewerBits(bits), text.pathFewerBitsDetail(file.bits)],
    [Path.MIXER, text.pathMixer, text.pathMixerDetail],
    [Path.NOT_KNOWN, text.pathSystemUnknown, text.pathSystemUnknownDetail],
  ];
  return {
    title, detail,
    steps: [
      { title: text.pathFrom(sources[library.source.type]), detail: longFormat(file) },
      ...possible.filter(([step]) => steps & step).map(([, title, detail]) => ({ title, detail })),
      { title: text.pathTo(outputName()), detail: bitsAndRate(bits, rate) },
    ],
  };
}

<script lang="ts">
// Settings, Sound. A browser does not tell where it plays, so there are no outputs to choose from.
import type { SoundState } from 'sotto';
import { library } from '$/backend/library.svelte';
import { sourceName } from '$/app/names';
import * as text from '$/shared/texts';
import Card from '$/ui/Card.svelte';
import Row from '$/ui/Row.svelte';
import Segmented from '$/ui/Segmented.svelte';
import Switch from '$/ui/Switch.svelte';
import Equaliser from './Equaliser.svelte';

let { equaliser }: { equaliser: number[] } = $props();
let sound = $state.raw(library.api.sound);
const set = async (changes: Partial<SoundState>) => { sound = await library.api.setSound(changes); };

const fades = [{ value: 0, text: text.settingsCrossfadeOff }, ...[3, 6, 12].map((s) => ({ value: s * 1000, text: text.settingsCrossfadeSeconds(s) }))];
/** The highest kbps. 0 is the original file. */
const qualities = [{ value: 0, text: text.settingsQualityBest }, { value: 320, text: text.settingsQualityGood }, { value: 128, text: text.settingsQualitySmall }];
</script>

<div><Equaliser {equaliser} /></div>
<div class="rows">
  <Card title={text.settingsBetweenTracks}>
    <Row title={text.settingsSameVolume}><Switch label={text.settingsSameVolume} on={sound.sameVolume} onchange={(sameVolume) => set({ sameVolume })} /></Row>
    <Row title={text.settingsCrossfade}><Segmented label={text.settingsCrossfade} look="small" choices={fades} value={sound.crossfade} onchange={(crossfade) => set({ crossfade })} /></Row>
  </Card>
  {#if library.source.canChooseQuality}
    <Card title={text.settingsStreamingQuality}>
      <!-- Only some browsers know whether a connection costs money, so one choice holds for all of them. -->
      <Row title={text.pathFrom(sourceName(library.source.type))}>
        <Segmented label={text.settingsStreamingQuality} look="small" choices={qualities} value={sound.quality} onchange={(quality) => set({ quality, qualityMobile: quality })} />
      </Row>
    </Card>
  {/if}
</div>

<style>
  .rows { --row: var(--setting-row); }
</style>

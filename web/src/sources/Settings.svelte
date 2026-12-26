<script lang="ts" module>
/** The part that is open. It stays while the app is open. */
let part = $state.raw<'music' | 'sound' | 'look'>('music');
</script>

<script lang="ts">
import { layout } from '$/app/layout.svelte';
import * as text from '$/shared/texts';
import TopBar from '$/shell/TopBar.svelte';
import Segmented from '$/ui/Segmented.svelte';
import Look from './Look.svelte';
import Music from './Music.svelte';
import type { SettingsData } from './settings';
import Sound from './Sound.svelte';

let { data }: { data: SettingsData } = $props();
const parts = [{ value: 'music' as const, text: text.settingsMusic }, { value: 'sound' as const, text: text.settingsSound }, { value: 'look' as const, text: text.settingsLook }];
</script>

{#if layout.phone}<TopBar title={text.navSettings} />{/if}
<header><h1>{text.navSettings}</h1><Segmented label={text.navSettings} look="chips" choices={parts} value={part} onchange={(next) => { part = next; }} /></header>
<div class={['columns', part]}>{#if part === 'music'}<Music {data} />{:else if part === 'sound'}<Sound equaliser={data.equaliser} />{:else}<Look />{/if}</div>

<style>
  header { padding: var(--page-top) var(--page-margin) 0; }
  h1 { font: var(--type-page-title); letter-spacing: var(--tracking-page-title); word-spacing: var(--words-page-title); margin-bottom: 20px; }
  .columns { display: grid; grid-template-columns: minmax(0, 1.3fr) minmax(0, 1fr); gap: 30px var(--settings-columns-gap); align-items: start; padding: 22px var(--page-margin) 0; }
  .columns :global(section + section) { margin-top: 30px; }
  .look { grid-template-columns: minmax(0, 760px); }
  @container main (max-width: 980px) { .columns { grid-template-columns: minmax(0, 1fr); max-width: calc(720px + 2 * var(--page-margin)); } }
  @media (max-width: 760px) {
    header { padding-top: calc(var(--top-bar) + var(--safe-top) + 14px); }
    h1 { margin-bottom: 14px; }
    .columns { gap: 28px; padding-top: 18px; }
  }
</style>

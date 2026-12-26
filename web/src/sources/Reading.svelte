<script lang="ts">
// The first line of a card about a source: how much music there is, or how far reading it is, and the button to look again.
import { Source } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';
let { tracks }: { tracks: number } = $props();

const says = $derived.by(() => {
  const { running, done, total } = library.scan;
  if (!running) return text.countTracks(tracks);
  if (total) return text.scanReading(done, total);
  return library.source.type === Source.LOCAL ? text.scanRunning : text.scanServerReading;
});
</script>

<div class={{ running: library.scan.running }}><span class="num">{says}</span><IconButton icon="refresh" look="row" label={text.scanAgain} onclick={() => library.api.scan(false)} /></div>

<style>
  div { display: flex; align-items: center; justify-content: space-between; height: 32px; margin-top: 8px; font: var(--type-nav-heading); color: var(--text2); }
  div :global(.icon-button) { margin-right: -7px; }
  .running :global(svg) { animation: turn 1.2s linear infinite; }
  @keyframes turn { to { transform: rotate(360deg); } }
</style>

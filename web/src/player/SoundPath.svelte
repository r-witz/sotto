<script lang="ts">
// The top of the menu of the output: the way of the sound from the file to the speakers.
import type { PathState } from 'sotto';
import { library } from '$/backend/library.svelte';
import { describe } from './path';

let path = $state.raw<PathState | null>(null);
const read = () => library.api.path().then((now) => { path = now; });
void read();
$effect(() => library.onChange(['track', 'player', 'outputs'], read));
const words = $derived(path && describe(path));
</script>

{#if words}
  <h3>{words.title}</h3>
  <p>{words.detail}</p>
  <ol>{#each words.steps as { title, detail } (title)}<li><span><b>{title}</b><small>{detail}</small></span></li>{/each}</ol>
{/if}

<style>
  h3 { font: var(--type-menu-title); padding: 8px 10px 4px; }
  p { font: var(--type-menu-text); color: var(--text2); padding: 0 10px 10px; }
  ol { padding: 4px 10px 6px; }
  li { display: grid; grid-template-columns: 18px 1fr; gap: 12px; padding-bottom: 14px; position: relative; }
  li::before { content: ""; width: 10px; height: 10px; border-radius: 50%; background: var(--at); margin: 5px 4px; }
  li:not(:last-child)::after { content: ""; position: absolute; left: 8px; top: 18px; bottom: -3px; width: 2px; background: var(--track); }
  b { display: block; font: var(--type-path-title); }
  small { display: block; font: var(--type-path-detail); color: var(--text2); }
  @media (max-width: 760px) { h3 { padding: 4px 12px 6px; } p { padding: 0 12px 14px; } ol { padding-left: 12px; } }
</style>

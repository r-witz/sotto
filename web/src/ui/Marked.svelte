<script lang="ts">
// A text that is bold where it matches what was searched for.
import { library } from '$/backend/library.svelte';
let { text, query }: { text: string; query?: string } = $props();
/** Pairs of a start and a length. */
let pairs = $state.raw<number[]>([]);

$effect(() => {
  let old = false;
  if (query) void library.api.highlight(text, query).then((found) => { if (!old) pairs = found; });
  return () => { old = true; };
});
const parts = $derived.by(() => {
  const all: string[] = [];
  let at = 0;
  for (let i = 0; query && i < pairs.length; i += 2) {
    const start = pairs[i]!, end = start + pairs[i + 1]!;
    all.push(text.slice(at, start), text.slice(start, end));
    at = end;
  }
  return [...all, text.slice(at)];
});
</script>

{#each parts as part, i (i)}{#if i % 2}<mark>{part}</mark>{:else}{part}{/if}{/each}

<style>
  mark { background: none; color: inherit; font-weight: 700; }
</style>

<script lang="ts">
// One sentence in the middle of an empty window, and perhaps what to do about it.
import Button from '$/ui/Button.svelte';
let { title, detail, action, onaction }: { title: string; detail?: string; action?: string; onaction?(): void } = $props();
</script>

<main>
  <h1>{title}</h1>
  {#if detail}<p>{detail}</p>{/if}
  {#if action && onaction}<Button onclick={onaction}>{action}</Button>{/if}
</main>

<style>
  main { position: relative; height: 100%; padding: 24px; display: flex; flex-direction: column; align-items: center; justify-content: center; text-align: center; }
  h1 { font: var(--type-section-title); letter-spacing: var(--tracking-section-title); text-wrap: balance; }
  p { font: var(--type-lead); color: var(--text2); margin-top: 6px; }
  main > :global(.main) { margin-top: 24px; }
</style>

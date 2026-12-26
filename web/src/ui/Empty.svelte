<script lang="ts">
// What stands where a list would be. Below it there can be a button.
import type { Snippet } from 'svelte';
let { title, detail, side, children }: { title: string; detail?: string; /** In a panel. */ side?: boolean; children?: Snippet } = $props();
</script>

<div class={['empty', { side }]}><h2>{title}</h2>{#if detail}<p>{detail}</p>{/if}{#if children}<div class="action">{@render children()}</div>{/if}</div>

<style>
  .empty { max-width: 484px; padding: 60px var(--page-margin); }
  .side { padding: 24px 20px; }
  h2 { font: var(--type-empty-title); }
  .action { margin-top: 20px; }
  p { color: var(--text2); margin-top: 4px; }
</style>

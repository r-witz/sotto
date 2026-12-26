<script lang="ts">
// The top of a page on a phone: back, and the title once that of the page has scrolled away.
import type { Snippet } from 'svelte';
import { router } from '$/app/router.svelte';
import { scroller } from '$/app/scroller.svelte';
import { navBack } from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';

let { title, children }: { title: string; children?: Snippet } = $props();
/** How far down the title of a page is, in px. */
const TITLE = 250;
const away = $derived(scroller.top > TITLE);
</script>

<div class={['top', { away }]}>
  <IconButton icon="chevron-left" look="glass" label={navBack} onclick={() => router.back()} />
  <span class="title cut" aria-hidden="true">{title}</span>
  <span class="end">{@render children?.()}</span>
</div>

<style>
  .top { position: fixed; z-index: 10; top: 0; left: 0; right: 0; height: calc(var(--top-bar) + var(--safe-top)); padding: var(--safe-top) 16px 0; display: flex; align-items: center; gap: 12px; }
  .top::before {
    content: ""; position: absolute; inset: 0; background: var(--glass); box-shadow: 0 1px 0 var(--line); opacity: 0; transition: opacity var(--time-top-bar);
    -webkit-backdrop-filter: blur(var(--top-bar-blur)); backdrop-filter: blur(var(--top-bar-blur));
  }
  .away::before { opacity: 1; }
  .top > :global(*) { position: relative; }
  .top :global(.icon-button) { --side: var(--header-icon); }
  .away :global(.icon-button) { background: none; box-shadow: none; -webkit-backdrop-filter: none; backdrop-filter: none; }
  .title { flex: 1; text-align: center; font: var(--type-label); opacity: 0; transition: opacity var(--time-top-bar); }
  .away .title { opacity: 1; }
  .end { min-width: var(--header-icon); display: flex; }
  .end > :global(:has(.done)) { display: contents; }
  .end :global(.done) { position: static; box-shadow: none; }
</style>

<script lang="ts">
// The top of a page of the library: its name, how to sort and filter it, and a field to find something in it. The tools stay in reach when the page scrolls.
import type { Snippet } from 'svelte';
import { Filter, type Sort } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { router } from '$/app/router.svelte';
import { scroller } from '$/app/scroller.svelte';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Finder from '$/ui/Finder.svelte';
import IconButton from '$/ui/IconButton.svelte';
import { openMenu } from '$/ui/overlay.svelte';
import CloudButton from '$/shell/CloudButton.svelte';
import Segmented from '$/ui/Segmented.svelte';
import type { Overview } from './overview';

let { of, count, children }: { of: Overview; count: number; /** More tools. */ children?: Snippet } = $props();
const { tools, sorts, find } = $derived(of);

/** The tools lie over the page once it is scrolled this far, in px. */
const away = $derived(scroller.top > (layout.phone ? 114 : 64));
const filters = $derived([
  { value: Filter.NONE, text: text.libraryFilterNone },
  // All files of a folder are on this device anyway.
  ...(library.source.canDownload ? [{ value: Filter.HERE, text: text.libraryFilterHere }] : []),
  { value: Filter.HIRES, text: text.libraryFilterHighResolution },
]);

/** Reads the page again, from its top. */
function changed() { tools.ready = router.reload().then(() => scroller.to(0)); }

function look(name: string) { tools.find = name; changed(); }
function choose<Value extends Sort | Filter>(event: MouseEvent, heading: string, choices: { value: Value; text: string }[], now: Value, set: (value: Value) => void) {
  openMenu(event.currentTarget as Element, {
    label: heading,
    items: [{ heading }, ...choices.map(({ value, text }) => ({ text, on: value === now, run: () => { set(value); changed(); } }))],
  });
}
const kinds = [{ value: '/albums', text: text.navAlbums }, { value: '/artists', text: text.navArtists }, { value: '/playlists', text: text.navPlaylists }];
</script>

<header>
  <h1>{layout.phone ? text.navLibrary : of.title}</h1>
  {#if layout.phone}<span class="round"><CloudButton /><IconButton icon="settings" look="tool" label={text.navSettings} onclick={() => router.go('/settings')} /></span>{:else}<p class="num">{of.count(count)}</p>{/if}
</header>
{#if layout.phone}<div class="kinds"><Segmented label={text.navLibrary} choices={kinds} value={of.path} onchange={(path) => router.go(path, { replace: true })} /></div>{/if}
<div class={['tools', { away }]}>
  {@render children?.()}
  {#if sorts.length}
    <IconButton
      icon="sort" look="tool" label={text.librarySort(sorts.find(({ value }) => value === tools.sort)!.text)} menu
      onclick={(event) => choose(event, text.librarySortBy, sorts, tools.sort, (sort) => tools.choose(sort, tools.filter))}
    />
    <IconButton
      icon="filter" look="tool" label={tools.filter === Filter.NONE ? text.libraryFilter : text.libraryFilterOn(filters.find(({ value }) => value === tools.filter)?.text ?? '')}
      on={tools.filter !== Filter.NONE} menu onclick={(event) => choose(event, text.libraryShowOnly, filters, tools.filter, (filter) => tools.choose(tools.sort, filter))}
    />
  {/if}
  <Finder label={find} value={tools.find} always={layout.phone} oninput={look} />
</div>

<style>
  .round { display: flex; gap: 8px; }
  header { padding: var(--page-top) var(--page-margin) 20px; }
  h1 { font: var(--type-page-title); letter-spacing: var(--tracking-page-title); word-spacing: var(--words-page-title); }
  p { color: var(--text2); margin-top: 4px; }
  /* They stand at the right of the name, and stop at the top of the window. */
  .tools {
    position: sticky; z-index: 8; top: var(--floating-tools-top); width: fit-content; height: var(--tool-button); margin: calc(-20px - var(--tool-button)) var(--page-margin) 20px auto;
    display: flex; gap: var(--tool-gap);
  }
  @media (max-width: 760px) {
    header { display: flex; align-items: center; justify-content: space-between; padding: calc(var(--page-top) + var(--safe-top)) 16px 0 var(--page-margin); }
    header :global(.icon-button) { --side: var(--header-icon); color: var(--text2); }
    .kinds { padding: 16px var(--page-margin) 0; }
    .tools { --field-icon: 17px; top: var(--safe-top); width: auto; height: auto; margin: 0; padding: 12px var(--page-margin) 10px; }
    .tools :global(.finder) { order: -1; }
    .tools::before {
      content: ""; position: absolute; z-index: -1; inset: calc(0px - var(--safe-top)) 0 0; background: var(--glass); box-shadow: 0 1px 0 var(--line); opacity: 0;
      transition: opacity var(--time-top-bar); -webkit-backdrop-filter: blur(var(--top-bar-blur)); backdrop-filter: blur(var(--top-bar-blur));
    }
    .away::before { opacity: 1; }
  }
  @media (min-width: 761px) {
    .away { --card: var(--glass); }
    .away :global(:is(.icon-button, .field)) { color: var(--text); -webkit-backdrop-filter: blur(var(--round-blur)); backdrop-filter: blur(var(--round-blur)); }
  }
</style>

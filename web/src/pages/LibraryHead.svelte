<script lang="ts">
// The top of a page of the library: its name, how to sort and filter it, and a field to find something in it.
import { Filter, type Sort } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { router } from '$/app/router.svelte';
import { scroller } from '$/app/scroller.svelte';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Field from '$/ui/Field.svelte';
import IconButton from '$/ui/IconButton.svelte';
import { openMenu } from '$/ui/overlay.svelte';
import Segmented from '$/ui/Segmented.svelte';
import type { Tools } from './tools.svelte';

interface Props { title: string; detail: string; /** The name of the field. */ find: string; tools: Tools; sorts: { sort: Sort; text: string }[] }
let { title, detail, find, tools, sorts }: Props = $props();

const sorted = $derived(sorts.find(({ sort }) => sort === tools.sort)!.text);
const filters = $derived([
  { filter: Filter.NONE, text: text.libraryFilterNone },
  // All files of a folder are on this device anyway.
  ...(library.source.canDownload ? [{ filter: Filter.HERE, text: text.libraryFilterHere }] : []),
  { filter: Filter.HIRES, text: text.libraryFilterHighResolution },
]);
// svelte-ignore state_referenced_locally (a page always keeps the same tools)
let open = $state.raw(tools.find !== '');
let field = $state.raw<HTMLElement>();
let opener = $state.raw<HTMLElement>();

/** Reads the page again, from its top. */
async function changed() { await router.reload(); scroller.to(0); }

function look(name: string) { tools.find = name; void changed(); }
function sort(event: MouseEvent) {
  openMenu(event.currentTarget as Element, {
    label: text.librarySortBy,
    items: [{ heading: text.librarySortBy }, ...sorts.map((one) => ({ text: one.text, on: one.sort === tools.sort, run: () => { tools.sort = one.sort; void changed(); } }))],
  });
}
function filter(event: MouseEvent) {
  openMenu(event.currentTarget as Element, {
    label: text.libraryShowOnly,
    items: [{ heading: text.libraryShowOnly }, ...filters.map((one) => ({ text: one.text, on: one.filter === tools.filter, run: () => { tools.filter = one.filter; void changed(); } }))],
  });
}
function show() { open = true; field?.querySelector('input')?.focus(); }
function leave(event: FocusEvent) { if (!tools.find && !(event.currentTarget as Element).contains(event.relatedTarget as Node | null)) open = false; }
function key(event: KeyboardEvent) {
  if (event.key !== 'Escape') return;
  event.stopPropagation();
  shut();
}
function shut() {
  tools.find = '';
  open = false;
  opener?.querySelector('button')?.focus();
  void changed();
}
const kinds = [{ value: '/albums', text: text.navAlbums }, { value: '/artists', text: text.navArtists }, { value: '/playlists', text: text.navPlaylists }];
</script>

{#snippet buttons()}
  <IconButton icon="sort" look="tool" label={text.librarySort(sorted)} menu onclick={sort} />
  <IconButton icon="filter" look="tool" label={tools.filter === Filter.NONE ? text.libraryFilter : text.libraryFilterOn(filters.find((one) => one.filter === tools.filter)!.text)} on={tools.filter !== Filter.NONE} menu onclick={filter} />
{/snippet}

<header>
  <div class="words"><h1>{layout.phone ? text.navLibrary : title}</h1>{#if !layout.phone}<p class="num">{detail}</p>{/if}</div>
  {#if !layout.phone}
    <div class="tools">
      {@render buttons()}
      <div class={['finder', { open }]} bind:this={field} onkeydown={key} role="presentation" onfocusout={leave}>
        <Field label={find} value={tools.find} tabindex={open ? 0 : -1} oninput={look} onclose={shut} />
        <span class={['opener', { open }]} bind:this={opener}><IconButton icon="search" look="tool" label={find} onclick={show} tabindex={open ? -1 : 0} /></span>
      </div>
    </div>
  {:else}
    <IconButton icon="settings" look="tool" label={text.navSettings} onclick={() => router.go('/settings')} />
  {/if}
</header>
{#if layout.phone}
  <div class="kinds"><Segmented label={text.navLibrary} choices={kinds} value={router.shown!.page.within} onchange={(path) => router.go(path, { replace: true })} /></div>
  <div class="tools row"><div class="always"><Field label={find} value={tools.find} oninput={look} /></div>{@render buttons()}</div>
{/if}

<style>
  header { display: flex; align-items: flex-end; justify-content: space-between; gap: 24px; padding: var(--page-top) var(--page-margin) 20px; }
  .words { min-width: 0; }
  h1 { font: var(--type-page-title); letter-spacing: var(--tracking-page-title); word-spacing: var(--words-page-title); }
  p { color: var(--text2); margin-top: 4px; }
  .tools { display: flex; align-items: center; gap: var(--tool-gap); }
  /* The button opens sideways into a field. */
  .finder { position: relative; width: var(--tool-button); height: var(--tool-button); border-radius: calc(var(--tool-button) / 2); overflow: hidden; transition: width var(--time-finder) var(--curve-standard); }
  .finder.open { width: var(--finder-width); }
  .opener { position: absolute; inset: 0; }
  .opener.open { visibility: hidden; }
  .finder:not(.open) :global(.field) { opacity: 0; pointer-events: none; }
  @media (max-width: 760px) {
    header { align-items: center; padding: calc(var(--page-top) + var(--safe-top)) 16px 0 var(--page-margin); }
    header :global(.icon-button) { --side: var(--header-icon); color: var(--text2); }
    .kinds { padding: 16px var(--page-margin) 0; }
    .row { padding: 12px var(--page-margin) 10px; }
    .always { --field-icon: 17px; flex: 1; min-width: 0; height: var(--tool-button); border-radius: calc(var(--tool-button) / 2); }
  }
</style>

<script lang="ts">
// A line for an album, an artist, a playlist or a track: its cover, two lines, and something at the right.
import { Kind } from 'sotto';
import type { Snippet } from 'svelte';
import type { Item } from '$/backend/items';
import { href } from '$/app/router.svelte';
import { rowRecentCover } from '$/shared/tokens';
import ItemCover from './ItemCover.svelte';

interface Props {
  item: Item;
  /** Instead of going to its page. */
  onclick?(event: MouseEvent): void;
  /** For a line that can be chosen: whether it is. */
  checked?: boolean;
  onmenu?(event: MouseEvent): void;
  end?: Snippet;
}
let { item, onclick, checked, onmenu, end }: Props = $props();
</script>

{#snippet inner()}
  <span class={['art', { round: item.kind === Kind.ARTIST }]}><ItemCover {item} size={rowRecentCover} /></span>
  <span class="words"><b class="cut">{item.title}</b><small class="cut">{item.detail}</small></span>
  {@render end?.()}
{/snippet}

{#if onclick}<button type="button" class="item" role={checked === undefined ? undefined : 'checkbox'} aria-checked={checked} {onclick}>{@render inner()}</button>
{:else}<a class="item" href={href(item.path)} oncontextmenu={(event) => { event.preventDefault(); onmenu?.(event); }}>{@render inner()}</a>{/if}

<style>
  .item { display: flex; align-items: center; gap: 14px; width: calc(100% + 20px); height: var(--row-recent); margin: 0 -10px; padding: 0 10px; border-radius: var(--row-recent-radius); }
  .item:focus-visible { outline-offset: -2px; border-radius: var(--row-recent-radius); }
  .art { flex: none; width: var(--row-recent-cover); height: var(--row-recent-cover); border-radius: var(--row-recent-cover-radius); overflow: hidden; }
  .round { border-radius: 50%; }
  .words { flex: 1; min-width: 0; }
  b { display: block; font: var(--type-recent-title); letter-spacing: var(--tracking-recent-title); }
  small { display: block; font: var(--type-recent-detail); color: var(--text2); }
  .item:active { background: var(--fill); }
  @media (hover: hover) { .item:hover { background: var(--row-on); } }
</style>

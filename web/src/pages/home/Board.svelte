<script lang="ts">
// The top of Home: squares, and next to them what was played last, as many rows as the squares are high. Without such rows the squares have the whole width.
import type { Snippet } from 'svelte';
import { columnsIn, layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { when } from '$/app/when';
import type { Item } from '$/backend/items';
import { openItemMenu } from '$/menus/item';
import { homeRecent } from '$/shared/texts';
import { firstDayColumns, homeColumnsGap, homeTopColumns, pageMargin, pinGap, pinsColumns, sixGap } from '$/shared/tokens';
import ItemRow from '$/ui/ItemRow.svelte';

interface Props {
  title: string;
  recent: readonly Item[];
  /** Next to the title. */
  corner?: Snippet<[columns: number]>;
  tiles: Snippet<[width: number, columns: number, gap: number]>;
}
let { title, recent, corner, tiles }: Props = $props();

const inner = $derived(scroller.width - 2 * layout.size(pageMargin));
const beside = $derived(recent.length > 0 && columnsIn(homeTopColumns, scroller.width, 0) === 2);
const place = $derived(beside ? (inner - layout.size(homeColumnsGap)) / 2 : inner);
const columns = $derived(columnsIn(recent.length ? pinsColumns : firstDayColumns, scroller.width, 0));
const gap = $derived(columns === 3 ? layout.size(pinGap) : layout.size(sixGap));
const width = $derived((place - (columns - 1) * gap) / columns);
</script>

<div class={['board', { beside }]}>
  <section>
    <header><h2>{title}</h2>{@render corner?.(columns)}</header>
    <div class="tiles" role="list" aria-label={title} style:gap="{gap}px" style:grid-template-columns="repeat({columns}, {width}px)">{@render tiles(width, columns, gap)}</div>
  </section>
  {#if recent.length}
    <section>
      <header><h2>{homeRecent}</h2></header>
      <div role="list" aria-label={homeRecent}>
        {#each recent as item (item.key)}
          <div role="listitem"><ItemRow {item} onmenu={(event) => openItemMenu(event, item)}>{#snippet end()}<span class="when">{when(item.played)}</span>{/snippet}</ItemRow></div>
        {/each}
      </div>
    </section>
  {/if}
</div>

<style>
  .board { display: grid; gap: var(--home-columns-gap); padding: 0 var(--page-margin); }
  .beside { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  section { min-width: 0; }
  header { display: flex; justify-content: space-between; height: 28px; margin-bottom: var(--section-header-gap); }
  h2 { font: var(--type-section-title); letter-spacing: var(--tracking-section-title); }
  .tiles { position: relative; display: grid; }
  .when { font: var(--type-recent-when); color: var(--text3); }
  @media (max-width: 760px) { header { margin-bottom: 12px; } }
</style>

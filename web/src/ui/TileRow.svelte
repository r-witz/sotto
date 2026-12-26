<script lang="ts" generics="Item">
// As many covers as fit next to each other. On a phone there are a few rows of them.
import type { Snippet } from 'svelte';
import { columnsIn, layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { gridColumnGap, homeSectionColumns, pageMargin, type Columns } from '$/shared/tokens';

interface Props { items: readonly Item[]; item: Snippet<[item: Item, width: number]>; columns?: Columns; phoneRows?: number; rows?: number; /** Between them, by layout. The usual one is wider between rows. */ gap?: readonly number[] }
let { items, item, columns: rule = homeSectionColumns, phoneRows = 2, rows = 1, gap: between }: Props = $props();

const gap = $derived(layout.size(between ?? gridColumnGap));
const columns = $derived(columnsIn(rule, scroller.width, gap));
const width = $derived((scroller.width - 2 * layout.size(pageMargin) - (columns - 1) * gap) / columns);
const shown = $derived(items.slice(0, columns * (layout.phone ? phoneRows : rows)));
</script>

<div class="tiles" role="list" style:grid-template-columns="repeat({columns}, minmax(0, 1fr))" style:gap={between && gap + 'px'}>
  {#each shown as one, i (i)}<div role="listitem">{@render item(one, width)}</div>{/each}
</div>

<style>
  .tiles { display: grid; gap: var(--grid-row-gap) var(--grid-column-gap); }
</style>

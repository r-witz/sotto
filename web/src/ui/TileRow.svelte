<script lang="ts" generics="Item">
// As many covers as fit next to each other. On a phone there are a few rows of them. For the Tab key all of them are one stop, and the arrow keys go on from there.
import type { Snippet } from 'svelte';
import { columnsIn, layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { target } from './keys';
import { gridColumnGap, homeSectionColumns, pageMargin, type Columns } from '$/shared/tokens';

interface Props { items: readonly Item[]; item: Snippet<[item: Item, width: number]>; columns?: Columns; phoneRows?: number; rows?: number; /** Between them, by layout. The usual one is wider between rows. */ gap?: readonly number[] }
let { items, item, columns: rule = homeSectionColumns, phoneRows = 2, rows = 1, gap: between }: Props = $props();

const gap = $derived(layout.size(between ?? gridColumnGap));
const columns = $derived(columnsIn(rule, scroller.width, gap));
const width = $derived((scroller.width - 2 * layout.size(pageMargin) - (columns - 1) * gap) / columns);
const shown = $derived(items.slice(0, columns * (layout.phone ? phoneRows : rows)));

let list: HTMLElement;
/** The one that had the focus last. */
let last = $state.raw(0);
const links = () => [...list.children].map((one) => one.querySelector('a')!);
$effect(() => { links().forEach((link, i) => { link.tabIndex = i === Math.min(last, shown.length - 1) ? 0 : -1; }); });
const indexOf = (event: Event) => [...list.children].findIndex((one) => one.contains(event.target as Element));
function key(event: KeyboardEvent) {
  const to = target(event, indexOf(event), shown.length, 1, columns);
  if (to !== undefined) links()[to]!.focus();
}
</script>

<!-- svelte-ignore a11y_no_noninteractive_element_interactions (the keys come from the links inside) -->
<div class="tiles" role="list" bind:this={list} onkeydown={key} onfocusin={(event) => { last = indexOf(event); }} style:grid-template-columns="repeat({columns}, minmax(0, 1fr))" style:gap={between && gap + 'px'}>
  {#each shown as one, i (i)}<div role="listitem">{@render item(one, width)}</div>{/each}
</div>

<style>
  .tiles { display: grid; gap: var(--grid-row-gap) var(--grid-column-gap); }
</style>

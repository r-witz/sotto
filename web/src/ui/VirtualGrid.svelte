<script lang="ts">
// A grid of covers of any length. The columns follow the width of the page. The arrow keys go from cover to cover.
import { tick, type Snippet } from 'svelte';
import { columnsIn, layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { coversColumns, gridColumnGap, gridRowGap, pageMargin, type Columns } from '$/shared/tokens';
import VirtualList from './VirtualList.svelte';

interface Props {
  count: number;
  /** For screen readers. */
  label: string;
  /** Draws one of them, so many px wide. */
  item: Snippet<[index: number, width: number, reach: boolean]>;
  /** The height of the words below a cover. */
  words: number;
  /** How many are side by side. */
  columns?: Columns;
  onnear?(from: number, to: number): Promise<void>;
}
let { count, label, item, words, columns: rule = coversColumns, onnear }: Props = $props();

const margin = $derived(layout.size(pageMargin));
const gap = $derived(layout.size(gridColumnGap));
const below = $derived(layout.size(gridRowGap));
const inner = $derived(Math.max(0, scroller.width - 2 * margin));
const columns = $derived(columnsIn(rule, inner, gap));
const width = $derived((inner - (columns - 1) * gap) / columns);
const rows = $derived(Math.ceil(count / columns));

let element: HTMLElement;
/** The cover that had the focus last. */
let last = $state.raw(-1);
const indexOf = (target: EventTarget | null) => Number((target as Element).closest<HTMLElement>('[data-index]')?.dataset.index);
async function key(event: KeyboardEvent) {
  if (event.ctrlKey || event.metaKey || event.altKey) return;
  const at = indexOf(event.target);
  const by = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -columns, ArrowDown: columns, Home: -at, End: count - 1 - at }[event.key];
  if (by === undefined || Number.isNaN(at)) return;
  event.preventDefault();
  event.stopPropagation();
  const to = at + by;
  if (to < 0 || to >= count) return;
  const height = width + words + below;
  scroller.reveal(scroller.offsetOf(element) + Math.floor(to / columns) * height, height);
  await onnear?.(to, to + 1);
  await tick();
  element.querySelector<HTMLElement>(`[data-index="${to}"] a`)?.focus({ preventScroll: true });
}
</script>

<!-- svelte-ignore a11y_no_noninteractive_element_interactions (the keys come from the links inside) -->
<div class="grid" role="list" aria-label={label} bind:this={element} onkeydown={key} onfocusin={(event) => { last = indexOf(event.target); }} style:padding="0 {margin}px" style:margin-bottom="{-below}px">
  <VirtualList count={rows} height={width + words + below} onnear={async (from, to) => onnear?.(from * columns, to * columns)}>
    {#snippet row(index, reach)}
      <div class="row" role="presentation" style:gap="{gap}px">
        {#each { length: Math.min(columns, count - index * columns) }, column}
          {const at = $derived(index * columns + column)}
          <div role="listitem" aria-setsize={count} aria-posinset={at + 1} data-index={at} style:width="{width}px">{@render item(at, width, reach && column === (last < 0 || Math.floor(last / columns) !== index ? 0 : last % columns))}</div>
        {/each}
      </div>
    {/snippet}
  </VirtualList>
</div>

<style>
  .row { display: flex; }
</style>

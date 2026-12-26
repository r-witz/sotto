<script lang="ts">
// A grid of covers of any length. The columns follow the width of the page. The arrow keys go from cover to cover.
import { tick, type Snippet } from 'svelte';
import { columnsIn, layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { coversColumns, gridColumnGap, gridRowGap, pageMargin, type Columns } from '$/shared/tokens';
import { target } from './keys';
import VirtualList from './VirtualList.svelte';

interface Props {
  count: number;
  /** Only so many rows of them. */
  most?: number;
  /** For screen readers. */
  label: string;
  /** Draws one of them, so many px wide. */
  item: Snippet<[index: number, width: number, reach: boolean]>;
  /** The height of the words below a cover. */
  words: number;
  /** How many are side by side. */
  columns?: Columns;
  /** Between two of them, and between two rows, by layout. */
  gap?: readonly number[];
  below?: readonly number[];
  /** Above the first row. */
  top?: readonly number[];
  /** What the scroll bar says at one of them. */
  name?(index: number): string;
  /** Where a letter begins, for the keyboard. */
  jump?(letter: string): Promise<number | undefined> | undefined;
  onnear?(from: number, to: number): Promise<void>;
}
let { count: all, most, label, item, words, columns: rule = coversColumns, gap: across = gridColumnGap, below: down = gridRowGap, top = [0, 0, 0], name, jump, onnear }: Props = $props();

const margin = $derived(layout.size(pageMargin));
const gap = $derived(layout.size(across));
const below = $derived(layout.size(down));
const inner = $derived(Math.max(0, scroller.width - 2 * margin));
const columns = $derived(columnsIn(rule, inner, gap));
const width = $derived((inner - (columns - 1) * gap) / columns);
const count = $derived(most ? Math.min(all, most * columns) : all);
const rows = $derived(Math.ceil(count / columns));
const height = $derived(width + words + below);

let element: HTMLElement;
/** The cover that had the focus last. */
let last = $state.raw(-1);
const indexOf = (target: EventTarget | null) => Number((target as Element).closest<HTMLElement>('[data-index]')?.dataset.index);
const start = () => scroller.offsetOf(element) + layout.size(top);
$effect(() => {
  if (!name) return;
  const say = name;
  scroller.name = (y) => say(Math.min(count - 1, Math.max(0, Math.floor((y - start()) / height)) * columns));
  return () => { scroller.name = null; };
});

async function key(event: KeyboardEvent) {
  const at = indexOf(event.target);
  if (Number.isNaN(at)) return;
  let to = target(event, at, count, Math.floor(scroller.height / height), columns);
  if (to === undefined && event.key.length === 1 && !event.ctrlKey && !event.metaKey && !event.altKey) {
    const place = jump?.(event.key);
    if (place) event.stopPropagation(); // here a letter is no shortcut
    to = await place;
  }
  if (to === undefined) return;
  scroller.reveal(start() + Math.floor(to / columns) * height, height);
  await onnear?.(to, to + 1);
  await tick();
  element.querySelector<HTMLElement>(`[data-index="${to}"] a`)?.focus({ preventScroll: true });
}
</script>

<!-- svelte-ignore a11y_no_noninteractive_element_interactions (the keys come from the links inside) -->
<div class="grid" role="list" aria-label={label} bind:this={element} onkeydown={key} onfocusin={(event) => { last = indexOf(event.target); }} style:padding="{layout.size(top)}px {margin}px 0" style:margin-bottom="{-below}px">
  <VirtualList count={rows} {height} onnear={async (from, to) => onnear?.(from * columns, to * columns)}>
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

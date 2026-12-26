<script lang="ts">
// A list of any length in which only the rows near the screen exist. All rows have the same height. The page scrolls, not the list.
// The arrow keys go from row to row, and stay on the same button.
import { tick, type Snippet } from 'svelte';
import { scroller } from '$/app/scroller.svelte';
import { Slots } from './slots';

interface Props {
  /** The number of rows. */
  count: number;
  /** Of one row, in px, with the gap below it. */
  height: number;
  /** `reach`: the Tab key stops at the buttons of this row. The whole list is one stop, and the arrow keys go on from there. */
  row: Snippet<[index: number, reach: boolean]>;
  /** For screen readers. Without it the rows are not a list of their own, and whoever draws them takes care of the keys. */
  label?: string;
  /** Told which rows will be needed soon, so that they can be fetched. */
  onnear?(from: number, to: number): Promise<void>;
}
let { count, height, row, label, onnear }: Props = $props();

let element = $state.raw<HTMLElement>();
/** Where the list begins in the page. */
let start = $state.raw(0);
/** The row with the focus. */
let focused = $state.raw(-1);
/** The row that the Tab key goes to: the one that had the focus last, or the first on the screen. */
let last = $state.raw(-1);
/** The way it was scrolled last: more rows are ready on that side. */
let downwards = true, before = 0;

$effect.pre(() => {
  void scroller.content;
  void scroller.width;
  if (element) start = scroller.offsetOf(element);
});

const range = $derived.by(() => {
  const { top, height: screen } = scroller;
  if (top !== before) downwards = top > before;
  before = top;
  const more = screen * 1.25, less = screen * 0.5;
  const from = Math.floor((top - start - (downwards ? less : more)) / height), to = Math.ceil((top - start + screen + (downwards ? more : less)) / height);
  return Math.max(0, Math.min(from, count)) + ':' + Math.max(0, Math.min(to, count)); // a text, so that nothing is drawn again while it stays the same
});
const slots = new Slots();
const shown = $derived.by(() => {
  const [from, to] = range.split(':').map(Number) as [number, number];
  return slots.show(from, to, focused < count ? focused : -1);
});
const reached = $derived.by(() => {
  const [from, to] = range.split(':').map(Number) as [number, number];
  return last >= from && last < to ? last : Math.max(from, Math.min(to - 1, Math.ceil((scroller.top - start) / height)));
});

$effect(() => {
  const [from, to] = range.split(':').map(Number) as [number, number];
  void onnear?.(from - (to - from), to + (to - from));
});

const rowOf = (target: EventTarget | null) => (target as Element | null)?.closest<HTMLElement>('[data-row]') ?? null;
const indexOf = (target: EventTarget | null) => Number(rowOf(target)?.dataset.row ?? -1);
const stops = (row: Element) => [...row.querySelectorAll<HTMLElement>('button, a')].filter((stop) => stop.dataset.unreached === undefined);

async function key(event: KeyboardEvent) {
  const by = event.key === 'ArrowDown' ? 1 : event.key === 'ArrowUp' ? -1 : 0, from = rowOf(event.target);
  if (!by || !from || event.ctrlKey || event.metaKey || event.altKey) return;
  const to = indexOf(from) + by, stop = stops(from).indexOf(event.target as HTMLElement);
  event.preventDefault();
  if (to < 0 || to >= count) return;
  scroller.reveal(start + to * height, height);
  await onnear?.(to, to + 1);
  await tick();
  const row = element!.querySelector(`[data-row="${to}"]`);
  if (row) stops(row).at(stop)?.focus({ preventScroll: true });
}
</script>

<div
  class="list"
  role={label ? 'list' : 'presentation'}
  aria-label={label}
  bind:this={element}
  style:height="{count * height}px"
  onfocusin={(event) => { focused = last = indexOf(event.target); }}
  onfocusout={(event) => { focused = indexOf(event.relatedTarget); }}
  onkeydown={label ? key : undefined}
>
  {#each shown as { slot, row: index } (slot)}
    <div
      class="row" role={label ? 'listitem' : 'presentation'} aria-setsize={label ? count : undefined} aria-posinset={label ? index + 1 : undefined}
      data-row={index} style:height="{height}px" style:top="{index * height}px"
    >{@render row(index, index === reached)}</div>
  {/each}
</div>

<style>
  .list { position: relative; contain: layout style; }
  .row { position: absolute; left: 0; right: 0; }
</style>

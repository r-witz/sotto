<script lang="ts">
// A list of any length in which only the rows near the screen exist. All rows have the same height. Not the list scrolls, but the page or panel it is in.
// The arrow keys go from row to row, and stay on the same button.
import { tick, type Snippet } from 'svelte';
import { follow } from '$/app/drag';
import { layout } from '$/app/layout.svelte';
import { scroller as page, type Scroller } from '$/app/scroller.svelte';
import { pageBottom, reorderTime } from '$/shared/tokens';
import { target } from './keys';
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
  /** What it is in. */
  scroller?: Scroller;
  /** A row that must not go away, however far it is. */
  keep?: number;
  /** The rows can be moved: with the mouse, at a handle (data-grip), and with the arrow keys there or with Alt. Resolves when the list has its new order. */
  onmove?(from: number, to: number): Promise<void>;
}
let { count, height, row, label, onnear, scroller = page, keep = -1, onmove }: Props = $props();

let element = $state.raw<HTMLElement>();
/** Where the list begins in the page. */
let start = $state.raw(0);
/** The row with the focus. */
let focused = $state.raw(-1);
/** The row that the Tab key goes to: the one that had the focus last, or the first on the screen. */
let last = $state.raw(-1);
/** The row that is being moved: its place, the place it would get, and how far it is from its own, in px. */
let carried = $state.raw<{ from: number; to: number; by: number; dropped?: boolean } | null>(null);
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
  return slots.show(from, to, carried?.from ?? (keep >= 0 ? keep : focused < count ? focused : -1));
});
const reached = $derived.by(() => {
  const [from, to] = range.split(':').map(Number) as [number, number];
  return last >= from && last < to ? last : Math.max(from, Math.min(to - 1, Math.ceil((scroller.top - start) / height)));
});

$effect(() => {
  const [from, to] = range.split(':').map(Number) as [number, number];
  void onnear?.(from - (to - from), to + (to - from));
});

/** The part of the screen at its edges where the page scrolls while a row is carried there, in px. */
const EDGE = 48;
const rowOf = (target: EventTarget | null) => (target as Element | null)?.closest<HTMLElement>('[data-row]') ?? null;
const indexOf = (target: EventTarget | null) => Number(rowOf(target)?.dataset.row ?? -1);
const stops = (row: Element) => [...row.querySelectorAll<HTMLElement>('button, a')].filter((stop) => stop.dataset.unreached === undefined);

async function key(event: KeyboardEvent) {
  const from = rowOf(event.target);
  if (onmove && from && (event.altKey || (event.target as Element).matches('[data-grip]')) && (event.key === 'ArrowUp' || event.key === 'ArrowDown')) {
    const at = indexOf(from), next = at + (event.key === 'ArrowUp' ? -1 : 1);
    event.preventDefault();
    if (next < 0 || next >= count) return;
    await onmove(at, next);
    return focus(next, stops(from).indexOf(event.target as HTMLElement));
  }
  const to = from && target(event, indexOf(from), count, Math.floor(scroller.height / height));
  if (to === null || to === undefined) return;
  return focus(to, stops(from!).indexOf(event.target as HTMLElement));
}

/** Puts the focus on another row, on the same button as `from`. */
export function go(to: number, from: HTMLElement): Promise<void> { return focus(to, stops(rowOf(from)!).indexOf(from)); }

async function focus(to: number, stop: number) {
  scroller.reveal(start + to * height, height);
  await onnear?.(to, to + 1);
  await tick();
  const row = element!.querySelector(`[data-row="${to}"]`);
  if (row) stops(row).at(stop)?.focus({ preventScroll: true });
}

const wait = () => new Promise((done) => setTimeout(done, layout.reducedMotion ? 0 : reorderTime));
function press(event: PointerEvent) {
  const target = event.target as Element, row = rowOf(target);
  if (!onmove || carried || !row || event.button || (!target.closest('[data-grip]') && (event.pointerType !== 'mouse' || target.closest('button:enabled')))) return;
  const from = indexOf(row), grabbed = event.clientY + scroller.top;
  let y = 0, frame = 0;
  const carry = () => {
    const by = Math.max(-from * height, Math.min((count - 1 - from) * height, y + scroller.top - grabbed));
    carried = { from, by, to: from + Math.round(by / height) };
  };
  // Near the edges the page scrolls, the faster the nearer.
  const scroll = () => {
    const high = y - EDGE * 2, low = y - (scroller.height - layout.size(pageBottom) - EDGE), speed = high < 0 ? high : Math.max(0, low);
    if (speed) { scroller.to(scroller.top + Math.max(-EDGE, Math.min(EDGE, speed)) / 4); carry(); }
    frame = requestAnimationFrame(scroll);
  };
  follow(event, (now, first) => {
    y = now.clientY;
    if (first) scroll();
    carry();
  }, async (cancelled) => {
    cancelAnimationFrame(frame);
    const to = cancelled ? from : carried!.to;
    carried = { from, to, by: (to - from) * height, dropped: true };
    await wait();
    if (to !== from) await onmove(from, to);
    carried = null;
  });
}
const shift = (index: number) => {
  if (!carried) return;
  const { from, to, by } = carried, y = index === from ? by : index > from && index <= to ? -height : index < from && index >= to ? height : 0;
  return `translateY(${y}px)`;
};

/** After the row at this place is gone: those below it close the gap, and the focus goes to the one that took its place. */
export function close(index: number): void {
  if (document.activeElement === document.body) void focus(Math.min(index, count - 1), 0);
  if (layout.reducedMotion) return;
  for (const row of element!.children) {
    if (indexOf(row) >= index) row.animate([{ transform: `translateY(${height}px)` }, { transform: 'none' }], { duration: reorderTime, easing: 'ease-out' });
  }
}
</script>

<div
  class={['list', { carrying: carried, movable: onmove }]}
  role={label ? 'list' : 'presentation'}
  aria-label={label}
  bind:this={element}
  style:height="{count * height}px"
  onfocusin={(event) => { focused = last = indexOf(event.target); }}
  onfocusout={(event) => { focused = indexOf(event.relatedTarget); }}
  onkeydown={label ? key : undefined}
  onpointerdown={press}
>
  {#each shown as { slot, row: index } (slot)}
    <div
      class={['row', { lifted: carried?.from === index, dropped: carried?.dropped }]} role={label ? 'listitem' : 'presentation'} aria-setsize={label ? count : undefined} aria-posinset={label ? index + 1 : undefined}
      data-row={index} style:height="{height}px" style:top="{index * height}px" style:transform={shift(index)}
    >{@render row(index, index === reached)}</div>
  {/each}
</div>

<style>
  .list { position: relative; contain: layout style; }
  .row { position: absolute; left: 0; right: 0; }
  .movable { cursor: grab; }
  .carrying .row { transition: transform var(--time-reorder) var(--curve-reorder); }
  .carrying .lifted { z-index: 3; border-radius: var(--row-recent-radius); background: var(--raise); box-shadow: var(--shadow-menu); cursor: grabbing; }
  .lifted:not(.dropped) { transition: none; }
</style>

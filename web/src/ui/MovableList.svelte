<script lang="ts">
// A long list whose rows can be moved and taken out, as far as there are functions for it. A row is dragged at its handle, any element with data-grip, or moved with the arrow keys there.
// Everywhere in a row, Alt with an arrow key moves it, and Delete takes it out. For a finger and a screen reader, a press on the handle offers both ways in a menu.
import { flushSync, type Snippet } from 'svelte';
import { follow } from '$/app/drag';
import { scrollAtEdges } from '$/app/edges';
import { arrive } from '$/app/glide';
import { scroller as page, type Scroller } from '$/app/scroller.svelte';
import { menuMoveDown, menuMoveUp } from '$/shared/texts';
import { openMenu } from './overlay.svelte';
import VirtualList from './VirtualList.svelte';

interface Props {
  count: number;
  height: number;
  /** `remove` takes the row out. */
  row: Snippet<[index: number, reach: boolean, remove: () => void]>;
  label: string;
  onnear?(from: number, to: number): Promise<void>;
  /** These two must change the list at once. */
  onmove?(from: number, to: number): void;
  onremove?(index: number): void;
  scroller?: Scroller;
  /** A mouse can take any part of a row. */
  anywhere?: boolean;
}
let { count, height, row: inner, label, onnear, onmove, onremove, scroller = page, anywhere = false }: Props = $props();

let box: HTMLElement, list: VirtualList;
/** The last press has dragged a row, so the click that ends it is none. */
let dragged = false;
/** The row that the pointer holds, the place it would go to, and how far it is from its own. */
let held = $state.raw(-1), place = $state.raw(-1), way = $state.raw(0);
/** The rows between stand aside. */
const aside = (index: number) => (index > held && index <= place ? -height : index < held && index >= place ? height : 0);
const lines = () => box.querySelectorAll<HTMLElement>('[data-row]');
const indexOf = (target: EventTarget | null) => Number((target as Element).closest<HTMLElement>('[data-row]')?.dataset.row ?? -1);

function press(event: PointerEvent) {
  const grip = (event.target as Element).closest('[data-grip]'), from = indexOf(event.target), rows = count;
  if (!onmove || event.button || from < 0 || !(grip || (anywhere && event.pointerType === 'mouse' && !(event.target as Element).closest('button')))) return;
  event.preventDefault();
  dragged = false;
  const start = event.clientY + scroller.top, top = box.getBoundingClientRect().top + scroller.top - scroller.offsetOf(box);
  let y = event.clientY, stop = () => {};
  const put = () => {
    way = y + scroller.top - start;
    place = Math.min(rows - 1, Math.max(0, from + Math.round(way / height)));
  };
  follow(event, (now, first) => {
    if (count !== rows) return end(); // the list has changed meanwhile, and this row is another one now
    y = now.clientY;
    if (first) { held = from; dragged = true; stop = scrollAtEdges(scroller, () => y - top, put); }
    put();
  }, () => {
    if (held < 0) return;
    const to = place, left = way - (to - from) * height;
    flushSync(() => { end(); if (to !== from) onmove!(from, to); });
    for (const line of lines()) if (indexOf(line) === to) arrive(line.firstElementChild!, `translateY(${left}px)`);
  });
  function end() { stop(); held = place = -1; }
}

export function remove(index: number): void {
  const focus = box.contains(document.activeElement) ? (document.activeElement as HTMLElement) : null;
  flushSync(() => onremove!(index));
  for (const line of lines()) if (indexOf(line) >= index) arrive(line.firstElementChild!, `translateY(${height}px)`);
  if (focus?.isConnected && count) void list.go(Math.min(index, count - 1), focus);
}

function key(event: KeyboardEvent) {
  const target = event.target as HTMLElement, from = indexOf(target);
  if (from < 0 || event.ctrlKey || event.metaKey) return;
  const by = onmove && (event.altKey || target.closest('[data-grip]')) ? { ArrowUp: -1, ArrowDown: 1 }[event.key] : undefined;
  if (!by && !(onremove && event.key === 'Delete')) return;
  event.preventDefault();
  event.stopPropagation();
  if (!by) return remove(from);
  move(from, by, target);
}

function move(from: number, by: number, focus: HTMLElement): void {
  const to = from + by;
  if (to < 0 || to >= count) return;
  flushSync(() => onmove!(from, to));
  for (const line of lines()) if (indexOf(line) === from || indexOf(line) === to) arrive(line.firstElementChild!, `translateY(${(indexOf(line) === to ? -by : by) * height}px)`);
  void list.go(to, focus);
}

function click({ target, detail }: MouseEvent) {
  const grip = (target as Element).closest<HTMLElement>('[data-grip]'), from = indexOf(target);
  if (!grip || !onmove || (detail && dragged)) return;
  openMenu(grip, { label: grip.ariaLabel!, items: [
    ...(from ? [{ text: menuMoveUp, run: () => move(from, -1, grip) }] : []),
    ...(from < count - 1 ? [{ text: menuMoveDown, run: () => move(from, 1, grip) }] : []),
  ] });
}
</script>

<div bind:this={box} role="presentation" onpointerdown={press} onkeydowncapture={key} onclick={click}>
  <VirtualList bind:this={list} {count} {height} {label} {onnear} {scroller} keep={held}>
    {#snippet row(index, reach)}
      <div class={{ aside: held >= 0, held: index === held }} style:transform={index === held ? `translateY(${way}px)` : aside(index) ? `translateY(${aside(index)}px)` : undefined}>
        {@render inner(index, reach, () => remove(index))}
      </div>
    {/snippet}
  </VirtualList>
</div>

<style>
  .aside { position: relative; transition: transform var(--time-reorder) var(--curve-reorder); }
  .held { transition: none; border-radius: 10px; background: var(--raise); box-shadow: var(--shadow-menu); }
  /* Above its neighbours. */
  div > :global([role="list"] > :has(> .held)) { z-index: 2; }
</style>

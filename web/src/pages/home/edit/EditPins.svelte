<script lang="ts">
// The pins with a cross each. They are moved by dragging, or with the arrow keys.
import { tick } from 'svelte';
import { follow } from '$/app/drag';
import { glide, moved, settle } from '$/app/glide';
import type { Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { homeMovePin, homeUnpin, messageUnpinned } from '$/shared/texts';
import Icon from '$/ui/Icon.svelte';
import ItemTile from '$/ui/ItemTile.svelte';
import { sayChange } from '$/ui/overlay.svelte';

let { pins: given, width, columns, gap }: { pins: Item[]; width: number; columns: number; gap: number } = $props();
/** Ahead of the library while one is being moved. */
let pins = $derived(given);
let held = $state.raw('');
const placeOf = (key: string) => pins.findIndex((pin) => pin.key === key);

function press(event: PointerEvent, key: string) {
  const tile = event.currentTarget as HTMLElement, grid = tile.parentElement!;
  if (event.button || (event.target as Element).closest('button')) return;
  event.preventDefault();
  tile.focus({ preventScroll: true });
  const from = placeOf(key), box = tile.getBoundingClientRect(), x = event.clientX - box.left, y = event.clientY - box.top;
  follow(event, (now) => {
    held = key;
    const area = grid.getBoundingClientRect(), left = now.clientX - area.left - x, top = now.clientY - area.top - y, step = width + gap;
    const column = Math.min(columns - 1, Math.max(0, Math.round(left / step))), to = Math.min(pins.length - 1, Math.max(0, Math.round(top / step)) * columns + column), at = placeOf(key);
    if (to !== at) glide(grid, () => { pins = moved(pins, at, to); }, tile);
    tile.style.transform = `translate(${left - tile.offsetLeft}px, ${top - tile.offsetTop}px)`;
  }, () => {
    held = '';
    settle(tile);
    tile.focus({ preventScroll: true }); // it was taken out of the page while it moved
    const to = placeOf(key);
    if (to !== from) void library.api.movePin(from, to);
  });
}

async function key(event: KeyboardEvent, item: Item) {
  const tile = event.currentTarget as HTMLElement, from = placeOf(item.key);
  if (event.target !== tile || event.ctrlKey || event.metaKey) return;
  if (event.key === 'Delete') { event.preventDefault(); return unpin(item, tile); }
  const by = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -columns, ArrowDown: columns }[event.key], to = from + (by ?? 0);
  if (!by) return;
  event.preventDefault();
  event.stopPropagation();
  if (to < 0 || to >= pins.length) return;
  glide(tile.parentElement!, () => { pins = moved(pins, from, to); });
  tile.focus(); // it was taken out of the page for a moment
  await library.api.movePin(from, to);
}

async function unpin({ kind, id, key, title }: Item, tile: Element) {
  const at = placeOf(key), parent = tile.parentElement!;
  await sayChange(messageUnpinned(title), library.api.pin(kind, id, false));
  if (!parent.contains(document.activeElement)) return;
  await tick();
  parent.querySelectorAll<HTMLElement>('.pin')[Math.min(at, pins.length - 1)]?.focus({ preventScroll: true });
}
</script>

{#each pins as item (item.key)}
  <!-- svelte-ignore a11y_no_noninteractive_tabindex, a11y_no_noninteractive_element_interactions (it is moved with the arrow keys, as its name says) -->
  <div
    class={['pin', { held: held === item.key }]} role="listitem" tabindex="0" aria-label={homeMovePin(item.title)}
    onpointerdown={(event) => press(event, item.key)} onkeydown={(event) => key(event, item)}
  >
    <ItemTile {item} {width} still />
    <button type="button" aria-label={homeUnpin(item.title)} title={homeUnpin(item.title)} onclick={(event) => unpin(item, event.currentTarget.parentElement!)}><Icon name="close" size={15} /></button>
  </div>
{/each}

<style>
  .pin { position: relative; cursor: grab; border-radius: var(--pin-radius); touch-action: none; }
  .pin:focus-visible { border-radius: var(--pin-radius); }
  .held { z-index: 2; opacity: var(--lifted-pin); cursor: grabbing; }
  button {
    position: absolute; top: 7px; right: 7px; width: var(--unpin); height: var(--unpin); border-radius: 50%; display: grid; place-items: center; background: var(--tile-button); color: var(--tile-text);
    transition: background-color var(--time-hover), transform var(--time-press);
  }
  button:active { transform: scale(var(--icon-press-scale)); }
  button:focus-visible { border-radius: 50%; }
  /* A finger gets more room than the cross takes. */
  button::after { content: ""; position: absolute; inset: -7px; }
  @media (hover: hover) { button:hover { background: var(--tile-button-hover); } }
</style>

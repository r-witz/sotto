<script lang="ts">
// The sections with a switch and a handle each. A mouse can take any part of one. While one moves, all of them fold to strips, so that the whole order is in view.
import { flushSync } from 'svelte';
import { Home } from 'sotto';
import { follow } from '$/app/drag';
import { scrollAtEdges } from '$/app/edges';
import { glide, moved, settle } from '$/app/glide';
import { scroller } from '$/app/scroller.svelte';
import { homeMoveSection, homeShowSection } from '$/shared/texts';
import { sectionStrip, sectionStripGap } from '$/shared/tokens';
import Icon from '$/ui/Icon.svelte';
import Switch from '$/ui/Switch.svelte';
import HomeShelf from '../HomeShelf.svelte';
import { saveOrder, type Shelf } from '../data';

let { shelves }: { shelves: Shelf[] } = $props();
const STEP = sectionStrip + sectionStripGap;

/** Switched-off sections wait at the end, so that opening the editor moves nothing. After that they stay where they are. */
// svelte-ignore state_referenced_locally
let order = $state.raw([...shelves.filter(({ shown }) => shown), ...shelves.filter(({ shown }) => !shown)].map(({ section, shown }) => ({ section, shown })));
let held = $state.raw<Home | null>(null);
const shown = $derived(order.flatMap((one) => { const shelf = shelves.find(({ section }) => section === one.section); return shelf ? [{ ...shelf, shown: one.shown }] : []; }));
const placeOf = (section: Home) => order.findIndex((one) => one.section === section);

function press(event: PointerEvent, section: Home) {
  const target = event.target as Element, strip = event.currentTarget as HTMLElement, box = strip.parentElement!;
  if (event.button || target.closest('[role=switch]') || (event.pointerType !== 'mouse' && !target.closest('.grip'))) return;
  event.preventDefault();
  const start = event.clientY, from = placeOf(section);
  /** Where the pointer is, and how far the page was scrolled when the sections had folded. */
  let y = start, scrolled = 0, stop = () => {};
  /** Folds or unfolds, and keeps the strip where it is on the screen. */
  const fold = (now: Home | null) => {
    const top = scroller.offsetOf(strip) - scroller.top;
    flushSync(() => { held = now; });
    scroller.to(scroller.offsetOf(strip) - top);
  };
  const place = () => {
    const way = y - start + scroller.top - scrolled, at = placeOf(section), to = Math.min(order.length - 1, Math.max(0, from + Math.round(way / STEP)));
    if (to !== at) glide(box, () => { order = moved(order, at, to); }, strip);
    strip.style.transform = `translateY(${way - (to - from) * STEP}px)`;
  };
  follow(event, (now, first) => {
    y = now.clientY;
    if (first) { fold(section); scrolled = scroller.top; stop = scrollAtEdges(scroller, () => y, place); }
    place();
  }, () => {
    stop();
    settle(strip);
    fold(null);
    void saveOrder(order);
  });
}

function key(event: KeyboardEvent, section: Home) {
  const from = placeOf(section), to = from + (event.key === 'ArrowUp' ? -1 : event.key === 'ArrowDown' ? 1 : 0), grip = event.currentTarget as HTMLElement, strip = grip.closest('section')!;
  if (to === from) return;
  event.preventDefault();
  event.stopPropagation();
  if (to < 0 || to >= order.length) return;
  glide(strip.parentElement!, () => { order = moved(order, from, to); });
  grip.focus({ preventScroll: true }); // it was taken out of the page for a moment
  scroller.reveal(scroller.offsetOf(strip), strip.offsetHeight);
  void saveOrder(order);
}

function toggle(section: Home, on: boolean) {
  order = order.map((one) => (one.section === section ? { ...one, shown: on } : one));
  void saveOrder(order);
}
</script>

<div class={{ folded: held !== null }}>
  {#each shown as shelf (shelf.section)}
    <!-- svelte-ignore a11y_no_static_element_interactions (for the keyboard there is the handle) -->
    <section class={{ off: !shelf.shown, held: held === shelf.section }} onpointerdown={(event) => press(event, shelf.section)}>
      <header>
        <h2>{shelf.title}</h2>
        <Switch label={homeShowSection(shelf.title)} on={shelf.shown} onchange={(on) => toggle(shelf.section, on)} />
        <button type="button" class="grip" aria-label={homeMoveSection(shelf.title)} onkeydown={(event) => key(event, shelf.section)}><Icon name="grip" /></button>
      </header>
      <div class="covers" inert><HomeShelf {shelf} /></div>
    </section>
  {/each}
</div>

<style>
  section { position: relative; padding: 0 var(--page-margin); margin-top: var(--section-gap); }
  header { display: flex; align-items: center; gap: 8px; height: var(--section-header); margin-bottom: var(--section-header-gap); }
  h2 { flex: 1; font: var(--type-section-title); letter-spacing: var(--tracking-section-title); }
  h2, .covers { transition: opacity var(--time-section-fade); }
  .off h2 { opacity: var(--hidden-section-title); }
  .off .covers { opacity: var(--hidden-section-grid); }
  .grip { width: 40px; height: 36px; margin-right: -10px; display: grid; place-items: center; color: var(--text3); cursor: grab; touch-action: none; border-radius: 10px; }
  .folded { cursor: grabbing; }
  .folded section { height: var(--section-strip); margin-top: var(--section-strip-gap); overflow: hidden; }
  .folded header { margin-bottom: 8px; }
  .folded .covers { height: 68px; overflow: hidden; -webkit-mask: linear-gradient(#000 30%, transparent); mask: linear-gradient(#000 30%, transparent); }
  .folded .grip { cursor: grabbing; }
  .folded .held { z-index: 4; overflow: visible; }
  .held::before { content: ""; position: absolute; z-index: -1; inset: 0 18px; border-radius: var(--section-strip-radius); background: var(--raise); box-shadow: var(--shadow-floating); }
  @media (hover: hover) { section { cursor: grab; } .grip:hover { color: var(--text); } }
  @media (max-width: 760px) { .held::before { inset: 0 10px; } }
</style>

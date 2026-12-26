<script lang="ts">
// The scroll bar of a long page. While it is held, a bubble names the place.
import { layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';

/** It fades this long after the page has stopped, in ms. */
const STAY = 900;
/** The hand is still after this time, in ms. */
const STILL = 80;

let track: HTMLElement, thumb: HTMLElement;
let moving = $state.raw(false);
/** Where in the thumb it is held, in px. -1: it is not. */
let held = $state.raw(-1);
const at = $derived(Math.min(1, scroller.top / scroller.most));
const name = $derived(held < 0 ? '' : scroller.name?.(scroller.top + at * scroller.height));

$effect(() => {
  if (!scroller.top) return;
  moving = true;
  const timer = setTimeout(() => { moving = false; }, STAY);
  return () => clearTimeout(timer);
});
// A light tap at each new name, on phones that can.
$effect(() => { if (name && layout.phone) navigator.vibrate?.(4); });

let timer = 0;
function rest() { scroller.hurried = false; }
function take(event: PointerEvent) {
  if (event.button) return;
  event.preventDefault();
  const { top, height } = thumb.getBoundingClientRect(), inside = event.clientY - top;
  held = inside >= 0 && inside <= height ? inside : height / 2;
  track.setPointerCapture(event.pointerId);
  move(event);
}
function move(event: PointerEvent) {
  if (held < 0) return;
  const { top, height } = track.getBoundingClientRect();
  scroller.hurried = true;
  clearTimeout(timer);
  timer = window.setTimeout(rest, STILL);
  scroller.to(Math.min(1, Math.max(0, (event.clientY - top - held) / (height - thumb.offsetHeight))) * scroller.most);
}
function leave() { held = -1; rest(); }
</script>

<div
  class={['track', { on: moving || held >= 0, held: held >= 0 }]} style:--at={at} aria-hidden="true" bind:this={track} onpointerdown={take} onpointermove={move} onpointerup={leave}
  onpointercancel={leave}
>
  <div class="thumb" bind:this={thumb}>{#if name}<span class="bubble num">{name}</span>{/if}</div>
</div>

<style>
  .track { position: absolute; z-index: 9; top: 8px; right: 0; bottom: var(--page-bottom); width: 16px; container-type: size; touch-action: none; }
  .thumb {
    position: absolute; right: 0; width: 100%; height: var(--thumb-height); transform: translateY(calc(var(--at) * (100cqh - var(--thumb-height)))); opacity: 0;
    transition: opacity var(--time-hover);
  }
  .thumb::before {
    content: ""; position: absolute; top: 0; bottom: 0; right: var(--thumb-margin); width: var(--thumb-width); border-radius: var(--thumb-width); background: var(--text3);
    transition: width var(--time-hover), background-color var(--time-hover);
  }
  .on .thumb { opacity: 1; }
  .held .thumb::before { width: var(--thumb-width-held); background: var(--text); }
  .bubble {
    position: absolute; right: var(--bubble-margin); top: 50%; height: var(--bubble-height); min-width: var(--bubble-height); padding: 0 var(--bubble-padding); border-radius: var(--bubble-height);
    display: grid; place-items: center; white-space: nowrap; transform: translateY(-50%); font: var(--type-section-title); letter-spacing: var(--tracking-section-title);
    background: var(--glass); box-shadow: var(--shadow-menu);
    -webkit-backdrop-filter: blur(var(--glass-blur)) saturate(var(--glass-saturation)); backdrop-filter: blur(var(--glass-blur)) saturate(var(--glass-saturation));
  }
  @media (hover: hover) { .track:hover .thumb { opacity: 1; } }
  @media (max-width: 760px) {
    .track { top: calc(68px + var(--safe-top)); bottom: calc(var(--page-bottom) + var(--safe-bottom)); width: 28px; pointer-events: none; }
    .on .thumb { pointer-events: auto; }
  }
</style>

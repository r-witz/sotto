<script lang="ts">
// A line to drag along, sideways or upwards. While it is dragged it follows the pointer; `onmove` tells every step and `onset` the end.
interface Props {
  /** 0 to 1. */
  value: number;
  label: string;
  /** The value in words, for screen readers. */
  say(value: number): string;
  /** What the arrow keys do: 1 for more, -1 for less. */
  onstep(direction: 1 | -1): void;
  onmove?(value: number): void;
  onset?(value: number): void;
  /** Shows what a place stands for, above the pointer. */
  hint?(value: number): string;
  upwards?: boolean;
  /** edge: on the upper edge of the player bar. large: in the large player. */
  look?: 'edge' | 'large' | 'line' | 'volume';
}
let { value, label, say, onstep, onmove, onset, hint, upwards = false, look = 'line' }: Props = $props();

let dragged = $state.raw<number | null>(null);
let pointed = $state.raw(0);
const shown = $derived(Math.min(1, Math.max(0, dragged ?? value)) || 0);

function place(event: PointerEvent): number {
  const { left, bottom, width, height } = (event.currentTarget as Element).getBoundingClientRect();
  return Math.min(1, Math.max(0, upwards ? (bottom - event.clientY) / height : (event.clientX - left) / width));
}
function press(event: PointerEvent) {
  if (event.button) return;
  (event.currentTarget as Element).setPointerCapture(event.pointerId);
  dragged = pointed = place(event);
  onmove?.(dragged);
}
function move(event: PointerEvent) {
  pointed = place(event);
  if (dragged === null) return;
  dragged = pointed;
  onmove?.(dragged);
}
function release() {
  if (dragged === null) return;
  onset?.(dragged);
  dragged = null;
}
function key(event: KeyboardEvent) {
  if (event.ctrlKey || event.metaKey || event.altKey) return;
  const more = event.key === 'ArrowRight' || event.key === 'ArrowUp', less = event.key === 'ArrowLeft' || event.key === 'ArrowDown';
  if (!more && !less) return;
  event.preventDefault();
  event.stopPropagation();
  onstep(more ? 1 : -1);
}
</script>

<div
  class={['slider', look, { upwards, dragged: dragged !== null }]}
  role="slider"
  tabindex="0"
  aria-label={label}
  aria-orientation={upwards ? 'vertical' : 'horizontal'}
  aria-valuemin="0"
  aria-valuemax="100"
  aria-valuenow={Math.round(shown * 100)}
  aria-valuetext={say(shown)}
  style:--p="{shown * 100}%"
  onpointerdown={press}
  onpointermove={move}
  onpointerup={release}
  onpointercancel={release}
  onkeydown={key}
>
  <span class="line"><span class="done"></span></span>
  <span class="rail"><span class="knob"></span></span>
  {#if hint}<em class="num" style:left="{(dragged ?? pointed) * 100}%" aria-hidden="true">{hint(dragged ?? pointed)}</em>{/if}
</div>

<style>
  .slider { --thick: var(--bar-progress); --side: 12px; position: relative; height: 20px; cursor: pointer; touch-action: none; }
  .slider:focus-visible { outline-offset: 0; }
  .line {
    position: absolute; left: 0; right: 0; top: 50%; height: var(--thick); margin-top: calc(var(--thick) / -2); border-radius: 4px; background: var(--track); overflow: hidden;
    transition: height var(--time-progress-grow), margin var(--time-progress-grow);
  }
  /* Moved, not resized: that needs no new layout, four times a second. */
  .done { position: absolute; inset: 0; border-radius: inherit; background: var(--at); transform: translateX(calc(var(--p) - 100%)); transition: background-color var(--time-accent); }
  .rail { position: absolute; left: 0; right: 0; top: 50%; height: 0; transform: translateX(var(--p)); pointer-events: none; }
  .knob {
    position: absolute; width: var(--side); height: var(--side); margin: calc(var(--side) / -2); border-radius: 50%; background: var(--knob); box-shadow: var(--shadow-knob);
    transform: scale(0); transition: transform var(--time-press);
  }
  .slider:hover .knob, .dragged .knob, .slider:focus-visible .knob { transform: none; }
  em {
    position: absolute; bottom: calc(50% + 13px); transform: translate(-50%, 4px); padding: 3px 8px; border-radius: 9px; background: var(--text); color: var(--page);
    font: var(--type-hover-time); opacity: 0; pointer-events: none; transition: opacity var(--time-quick), transform var(--time-volume-move) var(--curve-standard);
  }
  .dragged em { opacity: 1; transform: translate(-50%, 0); }
  @media (hover: hover) { .slider:hover em { opacity: 1; transform: translate(-50%, 0); } }

  .edge { --side: var(--bar-progress-knob); height: 24px; }
  .edge:hover, .edge.dragged { --thick: var(--bar-progress-hover); }

  .large { --thick: var(--now-progress); --side: var(--now-knob); height: 26px; }
  .large .knob { transform: none; }
  @media (max-width: 760px) { .large { height: 28px; } }

  .upwards { --thick: var(--volume-track); --side: var(--volume-knob); width: 44px; height: auto; flex: 1; }
  .upwards .line { left: 50%; right: auto; top: 0; bottom: 0; width: var(--thick); height: auto; margin: 0 0 0 calc(var(--thick) / -2); }
  .upwards .done { transform: translateY(calc(100% - var(--p))); }
  .upwards .rail { left: 50%; right: auto; top: 0; bottom: 0; width: 0; height: auto; transform: translateY(calc(100% - var(--p))); }
  .upwards .knob { transform: none; }
</style>

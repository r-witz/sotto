<script lang="ts">
// Ten bands from -12 to 12 dB. Press or drag anywhere in the graph, or use the arrow keys. When all are 0 it is off, and the sound stays as it is.
import { library } from '$/backend/library.svelte';
import { decibels } from '$/shared/format';
import * as text from '$/shared/texts';
import Card from '$/ui/Card.svelte';
import Segmented from '$/ui/Segmented.svelte';

let { equaliser }: { equaliser: number[] } = $props();

const MOST = 12, bands = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];
const presets: [name: string, levels: number[]][] = [
  [text.equaliserFlat, [0, 0, 0, 0, 0, 0, 0, 0, 0, 0]],
  [text.equaliserBass, [7, 6, 5, 3, 1, 0, 0, 0, 0, 0]],
  [text.equaliserWarm, [3, 4, 3, 2, 1, 0, -1, -2, -3, -3]],
  [text.equaliserVoice, [-5, -4, -2, 1, 3, 4, 4, 2, 0, -2]],
  [text.equaliserBright, [-1, -1, 0, 0, 0, 1, 2, 4, 5, 6]],
];
const choices = presets.map(([name], value) => ({ value, text: name }));

// svelte-ignore state_referenced_locally (nothing else changes it)
let levels = $state.raw(equaliser);
/** The band that is being dragged. */
let held = $state.raw(-1);
const preset = $derived(presets.findIndex(([, all]) => all.every((level, i) => level === levels[i])));

/** Where a level is in the graph, in percent from its top. Above and below there is some room. */
const ROOM = 42, height = (level: number) => 50 - (level / MOST) * ROOM;

/** A smooth line through all levels, in a box of 1000 x 100. */
const line = $derived.by(() => {
  const points = levels.map((level, i) => [(i + 0.5) * 100, height(level)] as const);
  points.unshift([0, points[0]![1]]);
  points.push([1000, points.at(-1)![1]]);
  const at = (i: number) => points[Math.min(Math.max(i, 0), points.length - 1)]!;
  return points.slice(1).reduce((path, end, i) => {
    const before = at(i - 1), start = at(i), after = at(i + 2);
    const bend = [start[0] + (end[0] - before[0]) / 6, start[1] + (end[1] - before[1]) / 6, end[0] - (after[0] - start[0]) / 6, end[1] - (after[1] - start[1]) / 6, ...end];
    return path + 'C' + bend.map((n) => n.toFixed(1));
  }, 'M' + points[0]);
});

function change(next: number[]) { levels = next; void library.api.setEqualiser(next); }
function set(band: number, level: number) {
  const rounded = Math.max(-MOST, Math.min(MOST, Math.round(level)));
  if (rounded !== levels[band]) change(levels.with(band, rounded));
}

function drag(event: PointerEvent & { currentTarget: HTMLElement }) {
  const graph = event.currentTarget, box = graph.getBoundingClientRect();
  if (event.type === 'pointerdown') {
    if (event.button) return;
    event.preventDefault();
    graph.setPointerCapture(event.pointerId);
    held = Math.max(0, Math.min(bands.length - 1, Math.floor(((event.clientX - box.left) / box.width) * bands.length)));
    graph.querySelectorAll<HTMLElement>('[role="slider"]')[held]!.focus({ preventScroll: true });
  }
  if (held >= 0) set(held, ((50 - ((event.clientY - box.top) / box.height) * 100) / ROOM) * MOST);
}

function key(event: KeyboardEvent, band: number) {
  const now = levels[band]!, { key } = event;
  const next = /^Arrow(Up|Right)$/.test(key) ? now + 1 : /^Arrow(Down|Left)$/.test(key) ? now - 1 : { PageUp: now + 3, PageDown: now - 3, Home: -MOST, End: MOST }[key];
  if (next === undefined) return;
  event.preventDefault();
  event.stopPropagation();
  set(band, next);
}
</script>

<Card title={text.settingsEqualiser}>
  <div class={['equaliser', { off: preset === 0 }]}>
    <Segmented label={text.settingsEqualiserPreset} {choices} value={preset} onchange={(i) => change(presets[i]![1])} />
    <div class="graph" role="presentation" onpointerdown={drag} onpointermove={drag} onlostpointercapture={() => { held = -1; }} ondblclick={(event) => {
      const band = (event.target as HTMLElement).dataset.band;
      if (band) set(Number(band), 0);
    }}>
      <svg viewBox="0 0 1000 100" preserveAspectRatio="none" aria-hidden="true"><path class="zero" d="M0 50H1000" /><path class="fill" d="{line}V50H0Z" /><path class="line" d={line} /></svg>
      {#each bands as hertz, i (hertz)}
        <span
          class={['knob', { held: held === i }]} role="slider" tabindex="0" data-band={i} data-level={decibels(levels[i]!)} style:left="{(i + 0.5) * 10}%" style:top="{height(levels[i]!)}%" onkeydown={(event) => key(event, i)}
          aria-label={hertz < 1000 ? text.equaliserBand(String(hertz)) : text.equaliserBandThousand(hertz / 1000)} aria-orientation="vertical" aria-valuemin="-12" aria-valuemax="12" aria-valuenow={levels[i]} aria-valuetext={decibels(levels[i]!)}
        ></span>
      {/each}
    </div>
    <div class="names num" aria-hidden="true">{#each bands as hertz (hertz)}<span>{hertz < 1000 ? hertz : hertz / 1000 + 'k'}</span>{/each}</div>
  </div>
</Card>

<style>
  .equaliser { padding: 10px 0 8px; }
  .equaliser :global(button) { padding: 0 4px; font: var(--type-equaliser-preset); }
  .graph {
    position: relative; height: var(--equaliser-height); margin: 20px -4px 0; cursor: ns-resize; touch-action: none;
    background: repeating-linear-gradient(90deg, transparent 0 calc(5% - .5px), var(--line) calc(5% - .5px) calc(5% + .5px), transparent calc(5% + .5px) 10%);
  }
  svg { position: absolute; inset: 0; width: 100%; height: 100%; overflow: visible; }
  path { fill: none; vector-effect: non-scaling-stroke; }
  .zero { stroke: var(--track); }
  .line { stroke: var(--at); stroke-width: 2.5; }
  .fill { fill: var(--at); opacity: .16; }
  .off .line { stroke: var(--text3); }
  .off .fill { opacity: 0; }
  .knob {
    position: absolute; width: var(--equaliser-knob); height: var(--equaliser-knob); margin: calc(var(--equaliser-knob) / -2); border-radius: 50%; background: var(--switch-knob-off);
    box-shadow: var(--shadow-equaliser-knob); transition: transform var(--time-hover);
  }
  .knob:focus-visible { border-radius: 50%; outline-color: var(--at); outline-offset: 3px; }
  .held { transform: scale(1.25); }
  .knob::after {
    content: attr(data-level); position: absolute; bottom: 20px; left: 50%; transform: translateX(-50%); padding: 2px 7px; border-radius: 8px; white-space: nowrap;
    background: var(--text); color: var(--page); font: var(--type-equaliser-value); opacity: 0; pointer-events: none; transition: opacity var(--time-hover);
  }
  .held::after, .knob:focus-visible::after { opacity: 1; }
  .names { display: grid; grid-template-columns: repeat(10, 1fr); margin: 9px -4px 0; text-align: center; font: var(--type-equaliser-label); color: var(--text2); }
  @media (hover: hover) { .knob:hover { transform: scale(1.25); } }
</style>

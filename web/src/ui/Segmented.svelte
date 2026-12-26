<script lang="ts" generics="Value extends string | number">
// One of a few choices, side by side. The arrow keys change it.
//   small  as wide as its words, for a row in Settings
//   chips  each on a ground of its own
import { arrows } from './arrows';

interface Props { label: string; choices: readonly { value: Value; text: string }[]; value: Value; look?: 'small' | 'chips'; onchange(value: Value): void }
let { label, choices, value, look, onchange }: Props = $props();
const at = $derived(choices.findIndex((choice) => choice.value === value));

function key(event: KeyboardEvent) {
  const next = arrows(event);
  if (next >= 0) onchange(choices[next]!.value);
}
</script>

<div class={['segments', look]} role="radiogroup" tabindex="-1" aria-label={label} style:--n={choices.length} style:--at-n={at} onkeydown={key}>
  {#each choices as { value: choice, text }, i (choice)}
    <button type="button" role="radio" aria-checked={choice === value} tabindex={i === Math.max(at, 0) ? 0 : -1} onclick={() => onchange(choice)}>{text}</button>
  {/each}
</div>

<style>
  .segments {
    position: relative; display: grid; grid-template-columns: repeat(var(--n), 1fr); height: var(--segment-height); padding: var(--segment-padding); border-radius: var(--segment-radius);
    background: var(--segment); box-shadow: var(--shadow-segment);
  }
  /* The ground of the chosen one slides to the next. Without one it is out of sight. */
  .segments::before {
    content: ""; position: absolute; top: var(--segment-padding); bottom: var(--segment-padding); left: var(--segment-padding); width: calc((100% - 2 * var(--segment-padding)) / var(--n));
    border-radius: var(--segment-item-radius); background: var(--on); box-shadow: var(--shadow-segment-on); transform: translateX(calc(100% * var(--at-n))); opacity: calc(var(--at-n) + 1);
    transition: transform var(--time-segment) var(--curve-standard);
  }
  button { position: relative; font: var(--type-segment); text-align: center; color: var(--text2); padding: 0 12px; }
  [aria-checked="true"] { color: var(--text); }
  @media (hover: hover) { button:hover { color: var(--text); } }

  .small, .chips { display: flex; flex: none; }
  .small { height: calc(var(--segment-height) - 2px); }
  .small::before, .chips::before { content: none; }
  .small button { padding: 0 14px; border-radius: var(--segment-item-radius); font: var(--type-segment-small); }
  .small [aria-checked="true"] { background: var(--on); box-shadow: var(--shadow-segment-on); }

  .chips { gap: var(--chip-gap); height: auto; padding: 0; background: none; box-shadow: none; }
  .chips button { height: var(--chip); padding: 0 16px; border-radius: var(--chip-radius); font: var(--type-chip); color: var(--text); background: var(--card); box-shadow: var(--shadow-card); }
  .chips [aria-checked="true"] { background: var(--text); color: var(--page); box-shadow: none; }
  @media (max-width: 760px) { .small button { padding: 0 12px; } .chips button { padding: 0 15px; } }
</style>

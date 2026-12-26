<script lang="ts" generics="Value extends string | number">
// One of a few choices, side by side. The arrow keys change it.
interface Props { label: string; choices: readonly { value: Value; text: string }[]; value: Value; onchange(value: Value): void }
let { label, choices, value, onchange }: Props = $props();
const at = $derived(choices.findIndex((choice) => choice.value === value));

function key(event: KeyboardEvent) {
  const by = event.key === 'ArrowRight' || event.key === 'ArrowDown' ? 1 : event.key === 'ArrowLeft' || event.key === 'ArrowUp' ? -1 : 0;
  if (!by) return;
  event.preventDefault();
  event.stopPropagation();
  const next = (at + by + choices.length) % choices.length;
  onchange(choices[next]!.value);
  (event.currentTarget as Element).querySelectorAll('button')[next]?.focus();
}
</script>

<div class="segments" role="radiogroup" tabindex="-1" aria-label={label} style:--n={choices.length} style:--at-n={at} onkeydown={key}>
  {#each choices as { value: choice, text } (choice)}
    <button type="button" role="radio" aria-checked={choice === value} tabindex={choice === value ? 0 : -1} onclick={() => onchange(choice)}>{text}</button>
  {/each}
</div>

<style>
  .segments {
    position: relative; display: grid; grid-template-columns: repeat(var(--n), 1fr); height: var(--segment-height); padding: var(--segment-padding); border-radius: var(--segment-radius);
    background: var(--segment); box-shadow: var(--shadow-segment);
  }
  /* The ground of the chosen one slides to the next. */
  .segments::before {
    content: ""; position: absolute; top: var(--segment-padding); bottom: var(--segment-padding); left: var(--segment-padding); width: calc((100% - 2 * var(--segment-padding)) / var(--n));
    border-radius: var(--segment-item-radius); background: var(--on); box-shadow: var(--shadow-segment-on); transform: translateX(calc(100% * var(--at-n)));
    transition: transform var(--time-segment) var(--curve-standard);
  }
  button { position: relative; font: var(--type-segment); text-align: center; color: var(--text2); padding: 0 12px; }
  [aria-checked="true"] { color: var(--text); }
  @media (hover: hover) { button:hover { color: var(--text); } }
</style>

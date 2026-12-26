<script lang="ts">
// On or off.
let { label, on, onchange }: { label: string; on: boolean; onchange(on: boolean): void } = $props();
</script>

<button type="button" role="switch" aria-checked={on} aria-label={label} onclick={() => onchange(!on)}><span></span></button>

<style>
  button {
    width: var(--switch-width); height: var(--switch-height); padding: var(--switch-padding); border-radius: calc(var(--switch-height) / 2); flex: none; background: var(--fill2);
    transition: background-color var(--time-switch);
  }
  button:focus-visible { border-radius: calc(var(--switch-height) / 2); }
  span {
    display: block; width: var(--switch-knob-size); height: var(--switch-knob-size); border-radius: 50%; background: var(--switch-knob-off); box-shadow: var(--shadow-switch-knob);
    transition: transform var(--time-switch) var(--curve-standard), background-color var(--time-switch);
  }
  [aria-checked="true"] { background: var(--a); }
  [aria-checked="true"] span { transform: translateX(calc(var(--switch-width) - var(--switch-height))); background: var(--switch-knob); }
</style>

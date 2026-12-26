<script lang="ts">
// Ends the editing of Home or a playlist. It stays in the corner while the page scrolls.
import { homeDone } from '$/shared/texts';
let { onclick }: { onclick(): void } = $props();
</script>

<div><button type="button" class="done" {onclick}>{homeDone}</button></div>

<style>
  div { position: sticky; z-index: 8; top: 0; height: 0; }
  .done {
    position: absolute; top: calc(var(--done-top) + var(--safe-top)); right: var(--done-right); height: var(--done-height); padding: 0 18px; border-radius: var(--done-radius);
    font: var(--type-done); background: var(--a); color: var(--ona); box-shadow: var(--shadow-done); transition: background-color var(--time-accent-button), color var(--time-accent-button), transform var(--time-press);
    --done-top: 38px; --done-right: 32px;
  }
  .done:active { transform: scale(var(--button-press-scale)); }
  .done:focus-visible { border-radius: var(--done-radius); }
  @media (max-width: 760px) { .done { --done-top: 14px; --done-right: 16px; padding: 0 20px; } }
</style>

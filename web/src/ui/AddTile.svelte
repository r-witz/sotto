<script lang="ts">
// A tile that does something: pins another thing, or shuffles everything.
import type { IconName } from '$/shared/icons';
import Icon from './Icon.svelte';
let { icon, text, main, onclick }: { icon: IconName; text: string; /** In the accent colour. */ main?: boolean; onclick(): void } = $props();
</script>

<button type="button" class={['add', { main }]} {onclick}><Icon name={icon} />{text}</button>

<style>
  .add {
    --glyph: var(--add-tile-icon); aspect-ratio: 1; width: 100%; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 8px; border-radius: var(--pin-radius);
    font: var(--type-add-tile); color: var(--text2); box-shadow: var(--shadow-dashed); transition: background-color var(--time-hover), color var(--time-hover), transform var(--time-press);
  }
  .main { --glyph: 30px; gap: 10px; font: var(--type-shuffle-tile); background: var(--a); color: var(--ona); box-shadow: none; }
  .add > :global(svg) { width: var(--glyph); height: var(--glyph); }
  .add:active { transform: scale(var(--tile-press-scale)); }
  .add:focus-visible { border-radius: var(--pin-radius); }
  @media (hover: hover) { .add:not(.main):hover { background: var(--fill); color: var(--text); } .main:hover { filter: brightness(var(--main-hover-brightness)); } }
  @media (max-width: 760px) { .add { gap: 4px; } .main { --glyph: 25px; gap: 7px; } }
</style>

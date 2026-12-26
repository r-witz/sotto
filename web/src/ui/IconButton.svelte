<script lang="ts">
// A round button with an icon.
//   plain  without a ground until the pointer is on it
//   row    the same, smaller, for lists
//   tool   on a card, for the tools of a page
//   glass  over the light of a cover
import type { Snippet } from 'svelte';
import type { IconName } from '$/shared/icons';
import Icon from './Icon.svelte';

interface Props {
  icon: IconName;
  label: string;
  look?: 'plain' | 'row' | 'tool' | 'glass';
  /** Switched on: in the accent colour. */
  on?: boolean;
  /** For a button that stays pressed: whether it is. */
  pressed?: boolean;
  /** For a button that opens something next to it: whether it is open. */
  expanded?: boolean;
  /** It opens a menu. */
  menu?: boolean;
  disabled?: boolean;
  tabindex?: number;
  onclick(event: MouseEvent & { currentTarget: HTMLButtonElement }): void;
  children?: Snippet;
}
let { icon, label, look = 'plain', on, pressed, expanded, menu, disabled, tabindex, onclick, children }: Props = $props();
</script>

<button
  type="button" class={['icon-button', look, { on }]} title={label} aria-label={label} aria-pressed={pressed} aria-expanded={expanded} aria-haspopup={menu ? 'menu' : undefined} {disabled} {tabindex} {onclick}
><Icon name={icon} />{@render children?.()}</button>

<style>
  .icon-button {
    width: var(--side); height: var(--side); border-radius: 50%; display: grid; place-items: center; color: var(--text2); flex: none;
    transition: color var(--time-hover), background-color var(--time-hover), transform var(--time-press);
  }
  .icon-button :global(svg) { width: var(--glyph); height: var(--glyph); }
  .plain { --side: var(--icon-button); --glyph: var(--icon-button-icon); }
  .row { --side: var(--row-button); --glyph: var(--row-button-icon); }
  .tool { --side: var(--tool-button); --glyph: 20px; background: var(--card); box-shadow: var(--shadow-card); }
  .glass {
    --side: var(--round-button); --glyph: 20px; color: var(--text); background: var(--round); box-shadow: var(--shadow-round);
    -webkit-backdrop-filter: blur(var(--round-blur)); backdrop-filter: blur(var(--round-blur));
  }
  .on { color: var(--at); }
  @media (max-width: 760px) { .tool, .glass { --glyph: 22px; } }
  .icon-button:active { transform: scale(var(--icon-press-scale)); }
  .icon-button:disabled { opacity: var(--off-opacity); cursor: default; pointer-events: none; }
  .icon-button:focus-visible { border-radius: 50%; }
  @media (hover: hover) { .icon-button:hover { color: var(--text); background: var(--fill); } .on:hover { color: var(--at); } }
</style>

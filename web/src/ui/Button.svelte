<script lang="ts">
// A button with a word on it.
//   main   the large one of a page, such as Play. There is one on a page at most
//   wide   as wide as the dialog it is in: what the dialog is for
//   quiet  the same, for the other way out
//   plain  the same, without a ground
//   small  in a row
import type { IconName } from '$/shared/icons';
import Bars from './Bars.svelte';
import Icon from './Icon.svelte';

interface Props {
  text: string;
  icon?: IconName;
  look?: 'main' | 'wide' | 'quiet' | 'plain' | 'small';
  disabled?: boolean;
  /** It takes a while: the text is only for screen readers then. */
  busy?: boolean;
  onclick(): void;
}
let { text, icon, look = 'main', disabled, busy, onclick }: Props = $props();
</script>

<button type="button" class={[look, { bare: !icon }]} {disabled} {onclick}>{#if icon}<Icon name={icon} />{/if}{#if busy}<Bars busy /><span class="hidden">{text}</span>{:else}{text}{/if}</button>

<style>
  button { display: inline-flex; align-items: center; justify-content: center; gap: 9px; flex: none; white-space: nowrap; transition: background-color var(--time-hover), transform var(--time-press); }
  button:active { transform: scale(var(--button-press-scale)); }
  button:disabled { opacity: var(--off-opacity); cursor: default; pointer-events: none; }
  .hidden { position: absolute; clip-path: inset(50%); }
  .main {
    height: var(--main-button-height); padding: 0 28px 0 24px; border-radius: var(--main-button-radius); font: var(--type-main-button); letter-spacing: var(--tracking-main-button);
    background: var(--a); color: var(--ona); box-shadow: var(--shadow-main-button);
    transition: background-color var(--time-accent-button), color var(--time-accent-button), transform var(--time-press);
  }
  .main.bare { padding: 0 28px; }
  .main:focus-visible { border-radius: var(--main-button-radius); }
  .wide, .quiet { width: 100%; height: var(--button-height); border-radius: var(--button-radius); font: var(--type-button); }
  .wide { background: var(--text); color: var(--page); }
  .wide:focus-visible, .quiet:focus-visible { border-radius: var(--button-radius); }
  .quiet, .small { background: var(--fill); }
  .plain { width: 100%; height: 44px; margin-top: 4px; font: var(--type-text-button); color: var(--text2); }
  .small { height: var(--button-small); padding: 0 14px; border-radius: calc(var(--button-small) / 2); font: var(--type-segment-small); }
  .small:focus-visible { border-radius: calc(var(--button-small) / 2); }
  @media (hover: hover) {
    .main:hover { filter: brightness(var(--main-hover-brightness)); }
    .quiet:hover, .small:hover { background: var(--fill2); }
    .plain:hover { color: var(--text); }
  }
</style>

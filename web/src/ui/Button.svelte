<script lang="ts">
// The large button of a page, such as Play. There is one on a page at most.
import type { Snippet } from 'svelte';
import type { HTMLButtonAttributes } from 'svelte/elements';
import type { IconName } from '$/shared/icons';
import Icon from './Icon.svelte';

interface Props extends HTMLButtonAttributes { icon?: IconName; children: Snippet }
let { icon, children, ...rest }: Props = $props();
</script>

<button type="button" {...rest} class={['main', { bare: !icon }, rest.class]}>{#if icon}<Icon name={icon} />{/if}{@render children()}</button>

<style>
  .main {
    height: var(--main-button-height); padding: 0 28px 0 24px; border-radius: var(--main-button-radius); display: inline-flex; align-items: center; justify-content: center; gap: 9px;
    flex: none; white-space: nowrap; font: var(--type-main-button); letter-spacing: var(--tracking-main-button); background: var(--a); color: var(--ona);
    box-shadow: var(--shadow-main-button); transition: background-color var(--time-accent-button), color var(--time-accent-button), transform var(--time-press);
  }
  .bare { padding: 0 28px; }
  .main:active { transform: scale(var(--button-press-scale)); }
  .main:disabled { opacity: var(--off-opacity); cursor: default; pointer-events: none; }
  .main:focus-visible { border-radius: var(--main-button-radius); }
  @media (hover: hover) { .main:hover { filter: brightness(var(--main-hover-brightness)); } }
</style>

<script lang="ts">
// A row in a card: an icon, one or two lines, and at its end a choice or something to press.
import type { Snippet } from 'svelte';
import type { IconName } from '$/shared/icons';
import Icon from './Icon.svelte';

interface Props {
  icon?: IconName;
  title: string;
  detail?: string;
  /** The detail says what is wrong. */
  bad?: boolean;
  /** One of several, and whether it is the chosen one. */
  chosen?: boolean;
  /** The whole row can be pressed. */
  onclick?(): void;
  children?: Snippet;
}
let { icon, title, detail, bad, chosen, onclick, children }: Props = $props();
</script>

{#snippet inside()}
  {#if icon}<span class="icon"><Icon name={icon} /></span>{/if}
  <span class="words"><span class="title">{title}</span>{#if detail}<span class={['detail', 'cut', { bad }]}>{detail}</span>{/if}</span>
  {@render children?.()}
{/snippet}

{#if onclick}
  <button type="button" class="row" role={chosen === undefined ? undefined : 'radio'} aria-checked={chosen} tabindex={chosen === false ? -1 : 0} {onclick}>{@render inside()}</button>
{:else}<div class="row">{@render inside()}</div>{/if}

<style>
  .row { display: flex; align-items: center; gap: 14px; width: 100%; min-height: var(--row, var(--source-row)); }
  .row:not(:last-child) { border-bottom: 1px solid var(--line); }
  .icon {
    width: var(--source-icon); height: var(--source-icon); border-radius: var(--source-icon-radius); display: grid; place-items: center; flex: none;
    background: var(--fill); box-shadow: inset 0 0 0 1px var(--line);
  }
  .icon :global(svg) { width: var(--source-icon-glyph); height: var(--source-icon-glyph); }
  .words { flex: 1; min-width: 0; }
  .title, .detail { display: block; }
  .title { font: var(--type-setting-row); overflow-wrap: anywhere; }
  .detail { font: var(--type-setting-detail); color: var(--text2); }
  .bad { color: var(--danger); }
  [role="radio"]::after {
    content: ""; width: var(--radio); height: var(--radio); border-radius: 50%; flex: none; box-shadow: inset 0 0 0 var(--radio-ring) var(--track); transition: box-shadow var(--time-segment);
  }
  [aria-checked="true"]::after { box-shadow: inset 0 0 0 var(--radio-on) var(--at); }
  @media (hover: hover) { [aria-checked="false"]:hover::after { box-shadow: inset 0 0 0 var(--radio-ring) var(--text3); } }
</style>

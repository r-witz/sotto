<script lang="ts">
// A field to find something in a list. The cross empties it.
import type { HTMLInputAttributes } from 'svelte/elements';
import { libraryClear } from '$/shared/texts';
import Icon from './Icon.svelte';

interface Props extends Omit<HTMLInputAttributes, 'value'> { value: string; label: string }
let { value = $bindable(), label, ...rest }: Props = $props();
let input: HTMLInputElement;
</script>

<div class="field">
  <Icon name="search" />
  <input bind:this={input} bind:value type="search" placeholder={label} aria-label={label} autocomplete="off" autocapitalize="off" spellcheck="false" {...rest} />
  {#if value}<button type="button" aria-label={libraryClear} onclick={() => { value = ''; input.focus(); }}><Icon name="close" /></button>{/if}
</div>

<style>
  .field {
    display: flex; align-items: center; gap: 9px; height: 100%; padding: 0 4px 0 11px; color: var(--text3); border-radius: inherit;
    background: var(--card); box-shadow: var(--shadow-card);
  }
  .field:focus-within { box-shadow: var(--shadow-field-focus); }
  .field :global(svg) { width: var(--field-icon); height: var(--field-icon); }
  input { flex: 1; min-width: 0; height: 100%; padding: 0; border: 0; background: none; color: var(--text); font: var(--type-finder); appearance: none; user-select: text; -webkit-user-select: text; }
  input:focus-visible { outline: none; }
  input::placeholder { color: var(--text3); opacity: 1; }
  input::-webkit-search-cancel-button { display: none; }
  button { width: 30px; height: 30px; display: grid; place-items: center; border-radius: 50%; }
</style>

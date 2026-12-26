<script lang="ts">
// A field to find something in a list. The cross empties it.
import type { Snippet } from 'svelte';
import type { Attachment } from 'svelte/attachments';
import { dialogClose, libraryClear } from '$/shared/texts';
import Icon from './Icon.svelte';
import IconButton from './IconButton.svelte';

interface Props {
  value: string;
  label: string;
  /** The cross is always there and closes the field. */
  onclose?(): void;
  tabindex?: number;
  oninput(value: string): void;
  /** Gets the field itself. */
  attach?: Attachment<HTMLInputElement>;
  /** At its end. */
  children?: Snippet;
}
let { value, label, onclose, tabindex, oninput, attach, children }: Props = $props();
let input: HTMLInputElement;

function clear() {
  oninput('');
  input.focus();
}
</script>

<div class="field">
  <Icon name="search" />
  <input
    bind:this={input} {value} type="search" placeholder={label} aria-label={label} autocomplete="off" autocapitalize="off" spellcheck="false" enterkeyhint="search" {tabindex} {@attach attach}
    oninput={(event) => oninput(event.currentTarget.value)}
  />
  {#if onclose}<IconButton icon="close" label={dialogClose} onclick={onclose} />
  {:else if value}<IconButton icon="close" label={libraryClear} onclick={clear} />{/if}
  {@render children?.()}
</div>

<style>
  .field {
    display: flex; align-items: center; gap: var(--field-gap, 7px); height: 100%; padding-left: var(--field-start, 12px); color: var(--text3); border-radius: inherit;
    background: var(--card); box-shadow: var(--shadow-card);
  }
  .field:focus-within { box-shadow: var(--shadow-field-focus); }
  .field > :global(svg) { width: var(--field-icon); height: var(--field-icon); }
  input { flex: 1; min-width: 0; height: 100%; padding: 0; border: 0; background: none; color: var(--text); font: var(--type-finder); appearance: none; user-select: text; -webkit-user-select: text; }
  input:focus-visible { outline: none; }
  input::placeholder { color: var(--text3); opacity: 1; }
  input::-webkit-search-cancel-button { display: none; }
  @media (max-width: 760px) { .field { gap: var(--field-gap, 9px); } }
</style>

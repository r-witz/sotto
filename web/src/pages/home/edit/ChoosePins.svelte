<script lang="ts">
// Everything that can be pinned, with a tick on what is. A press pins it or takes it away at once.
import type { Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { pinFind, pinNothingFound, pinTooMany } from '$/shared/texts';
import Field from '$/ui/Field.svelte';
import Icon from '$/ui/Icon.svelte';
import ItemRow from '$/ui/ItemRow.svelte';
import { say } from '$/ui/overlay.svelte';
import { choices, matches } from './choose';

let { data }: { data: { items: Item[]; pinned: string[]; most: number } } = $props();
let name = $state.raw('');
// svelte-ignore state_referenced_locally (the dialog keeps what it was opened with until something is typed)
let items = $state.raw(data.items), pinned = $state.raw(data.pinned);
let list: HTMLElement;

async function look(value: string) {
  name = value;
  const found = await (value.trim() ? matches(value) : choices());
  if (name !== value) return;
  items = found;
  list.scrollTop = 0;
}
function toggle({ kind, id, key }: Item) {
  const on = !pinned.includes(key);
  if (on && pinned.length >= data.most) return say(pinTooMany);
  pinned = on ? [...pinned, key] : pinned.filter((one) => one !== key);
  void library.api.pin(kind, id, on);
}
</script>

<div class="find"><Field label={pinFind} value={name} oninput={look} /></div>
<div class="list" bind:this={list} role="group" aria-label={pinFind}>
  {#each items as item (item.key)}
    {const on = $derived(pinned.includes(item.key))}
    <ItemRow {item} checked={on} onclick={() => toggle(item)}>{#snippet end()}<span class={['tick', { on }]}>{#if on}<Icon name="check" size={16} />{/if}</span>{/snippet}</ItemRow>
  {:else}
    <p>{pinNothingFound}</p>
  {/each}
</div>

<style>
  .find { --field-gap: 11px; --field-start: 10px; flex: none; height: var(--dialog-field); margin-bottom: 10px; border-radius: var(--dialog-field-radius); }
  /* As high as the dialog can be, whatever was found, so that it does not change its size while somebody types. */
  .list { height: 100vh; flex-shrink: 1; min-height: 0; margin: 0 -10px -10px; padding: 0 10px; overflow: hidden auto; overscroll-behavior: contain; scrollbar-width: thin; scrollbar-color: var(--fill2) transparent; }
  .tick { flex: none; width: var(--tick); height: var(--tick); border-radius: 50%; display: grid; place-items: center; box-shadow: inset 0 0 0 2px var(--track); }
  .on { background: var(--a); color: var(--ona); box-shadow: none; }
  p { padding: 24px 0; text-align: center; color: var(--text2); }
</style>

<script lang="ts">
// A round button that opens sideways into a field to find something. On a phone the field may always be open.
import Field from './Field.svelte';
import IconButton from './IconButton.svelte';

interface Props { label: string; value: string; look?: 'tool' | 'glass'; always?: boolean; oninput(value: string): void }
let { label, value, look = 'tool', always, oninput }: Props = $props();

let element: HTMLElement;
// svelte-ignore state_referenced_locally (only at the start)
let asked = $state.raw(value !== '');
const open = $derived(always || asked);

function show() { asked = true; element.querySelector('input')!.focus(); }
function leave(event: FocusEvent) { if (!value && !element.contains(event.relatedTarget as Node | null)) asked = false; }
function shut() {
  asked = false;
  oninput('');
  element.querySelector<HTMLElement>('.opener button')?.focus();
}
function key(event: KeyboardEvent) {
  if (event.key !== 'Escape' || always) return;
  event.stopPropagation();
  shut();
}
</script>

<div class={['finder', look, { open }]} bind:this={element} onkeydown={key} role="presentation" onfocusout={leave}>
  <Field {label} {value} tabindex={open ? 0 : -1} {oninput} onclose={always ? undefined : shut} />
  {#if !always}<span class="opener"><IconButton icon="search" {look} {label} onclick={show} tabindex={open ? -1 : 0} /></span>{/if}
</div>

<style>
  .finder {
    --side: var(--tool-button); --open: var(--finder-width);
    position: relative; width: var(--side); height: var(--side); border-radius: var(--side); overflow: hidden; flex: none; transition: width var(--time-finder) var(--curve-standard);
  }
  .glass { --side: var(--round-button); --open: var(--finder-width-playlist); }
  .open { width: var(--open); }
  .opener { position: absolute; inset: 0; }
  .open .opener { visibility: hidden; }
  .finder:not(.open) :global(.field) { opacity: 0; pointer-events: none; }
  @media (max-width: 760px) { .open { flex: 1; width: 0; } }
</style>

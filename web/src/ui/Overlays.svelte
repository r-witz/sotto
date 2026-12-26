<script lang="ts">
// Draws the menu or dialog that is open, and the message.
import { messageUndo } from '$/shared/texts';
import { closeOverlay, overlay } from './overlay.svelte';
import Dialog from './Dialog.svelte';
import Menu from './Menu.svelte';

const open = $derived(overlay.menu !== null || overlay.dialog !== null);
function press(event: PointerEvent) {
  if (event.target !== event.currentTarget) return;
  event.preventDefault(); // what lies below does not get the press
  closeOverlay();
}
</script>

<div class={['layer', { open, dim: overlay.dialog !== null }]} onpointerdown={press} oncontextmenu={(event) => event.preventDefault()} role="presentation">
  {#if overlay.menu}{#key overlay.menu}<Menu place={overlay.menu.place} content={overlay.menu.content} />{/key}{/if}
  {#if overlay.dialog}<Dialog component={overlay.dialog.component} label={overlay.dialog.label} />{/if}
</div>

<div class={['message', { shown: overlay.message !== null, low: overlay.dialog !== null }]} role="status">
  {#if overlay.message}
    <span class="cut">{overlay.message.text}</span>
    {#if overlay.message.undo}<button type="button" onclick={overlay.message.undo}>{messageUndo}</button>{/if}
  {/if}
</div>

<style>
  .layer { position: fixed; inset: 0; z-index: 50; pointer-events: none; }
  .open { pointer-events: auto; }
  .dim { background: var(--scrim-dialog); display: grid; place-items: center; }
  .message {
    position: fixed; z-index: 60; left: 50%; bottom: calc(var(--toast-bottom) + var(--safe-bottom)); height: var(--toast); padding: 0 var(--toast-padding); border-radius: var(--toast-radius);
    max-width: calc(100vw - 32px); display: flex; align-items: center; gap: 16px; white-space: nowrap; font: var(--type-toast); background: var(--text); color: var(--page);
    opacity: 0; transform: translate(-50%, 16px); pointer-events: none; transition: opacity var(--time-toast-fade), transform var(--time-toast-in) var(--curve-standard);
  }
  .shown { opacity: 1; transform: translate(-50%, 0); pointer-events: auto; }
  .low { bottom: var(--toast-bottom-dialog); }
  button { font: var(--type-toast-action); padding: 10px 0; }
  @media (max-width: 760px) {
    .open { background: var(--scrim); }
    .dim { place-items: end stretch; }
  }
</style>

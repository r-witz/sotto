<script lang="ts">
// Draws the menu or dialog that is open, and the message.
import { closeOverlay, overlay } from './overlay.svelte';
import { more } from '$/app/more.svelte';

const open = $derived(overlay.menu !== null || overlay.dialog !== null);
function press(event: PointerEvent) {
  if (event.target !== event.currentTarget) return;
  event.preventDefault(); // what lies below does not get the press
  closeOverlay();
}
</script>

<div class={['layer', { open, dim: overlay.dialog !== null }]} onpointerdown={press} oncontextmenu={(event) => event.preventDefault()} role="presentation">
  {#if overlay.menu && more.now}{#key overlay.menu}<more.now.Menu place={overlay.menu.place} content={overlay.menu.content} />{/key}{/if}
  {#if overlay.dialog && more.now}{#key overlay.dialog}<more.now.Dialog dialog={overlay.dialog} />{/key}{/if}
</div>

<div class={['message', { shown: overlay.telling, low: overlay.dialog !== null }]} role="status">
  {#if overlay.message}{#key overlay.message}<span class="cut">{overlay.message.text}</span>{/key}
    {#if overlay.message.run}<button type="button" onclick={overlay.message.run}>{overlay.message.action}</button>{/if}{/if}
</div>

<style>
  .layer { position: fixed; inset: 0; z-index: 50; pointer-events: none; }
  .open { pointer-events: auto; }
  .dim { background: var(--scrim-dialog); display: grid; place-items: center; }
  .message {
    position: fixed; z-index: 60; left: 50%; bottom: calc(var(--toast-bottom) + var(--safe-bottom)); height: var(--toast); padding: 0 var(--toast-padding); border-radius: var(--toast-radius);
    max-width: calc(100vw - 32px); display: flex; align-items: center; gap: 16px; white-space: nowrap; font: var(--type-toast); background: var(--text); color: var(--page);
    visibility: hidden; opacity: 0; transform: translate(-50%, 16px); transition: opacity var(--time-toast-fade), transform var(--time-toast-in) var(--curve-standard), visibility 0s var(--time-toast-fade);
  }
  .shown { visibility: visible; opacity: 1; transform: translate(-50%, 0); transition-delay: 0s; }
  .low { bottom: var(--toast-bottom-dialog); }
  button { font: var(--type-toast-action); padding: 10px 0; }
  @media (max-width: 760px) {
    .open { background: var(--scrim); }
    .dim { place-items: end stretch; }
  }
</style>

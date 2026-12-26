<script lang="ts">
// Asks for a folder that the browser has closed.
import { router } from '$/app/router.svelte';
import * as text from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';
import { closed, open } from './closed.svelte';

const folder = $derived(closed.folder), asks = $derived(folder?.state === 'waits');
</script>

<!-- Settings says the same in its list of folders. -->
{#if folder && router.shown?.path !== '/settings'}
  <div class="notice" role="status">
    <span>{asks ? text.webFolderAsks(folder.name) : text.webFolderForgotten(folder.name)}</span>
    <button type="button" onclick={() => open(folder)}>{asks ? text.webFolderAllow : text.webFolderChoose}</button>
    <IconButton icon="close" look="row" label={text.dialogClose} onclick={closed.putOff} />
  </div>
{/if}

<style>
  .notice {
    position: absolute; z-index: 5; right: var(--bar-margin); bottom: calc(var(--toast-bottom) - 8px + var(--safe-bottom)); max-width: calc(100% - 2 * var(--bar-margin)); min-height: var(--toast);
    padding: 4px 6px 4px var(--toast-padding); border-radius: var(--toast-radius); display: flex; align-items: center; gap: 16px; font: var(--type-toast); background: var(--sheet); box-shadow: var(--shadow-menu);
  }
  .notice span { color: var(--text2); overflow-wrap: anywhere; }
  .notice :global(.icon-button) { margin-left: -12px; }
  button { font: var(--type-toast-action); padding: 10px 0; white-space: nowrap; }
</style>

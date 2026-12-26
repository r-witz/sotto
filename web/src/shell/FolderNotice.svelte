<script lang="ts">
// Browsers ask again before a page may read a folder it was given earlier, and some forget the folder altogether. Both need a click.
import { pick } from 'sotto';
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';

/** Folders that were put off until the next start. */
let later = $state.raw<readonly string[]>([]);
const waiting = $derived(library.folders.find(({ name, state }) => (state === 'waits' || state === 'choose') && !later.includes(name)));

async function allow() {
  const { api } = library;
  if (waiting!.state === 'waits') return api.allowFolder(waiting!.name);
  const folder = await pick();
  if (folder) await api.addFolder(folder);
}
</script>

<!-- Settings says the same in its list of folders. -->
{#if waiting && router.shown?.path !== '/settings'}
  <div class="notice" role="status">
    <span>{waiting.state === 'waits' ? text.webFolderAsks(waiting.name) : text.webFolderForgotten(waiting.name)}</span>
    <button type="button" onclick={allow}>{waiting.state === 'waits' ? text.webFolderAllow : text.webFolderChoose}</button>
    <IconButton icon="close" look="row" label={text.dialogClose} onclick={() => { later = [...later, waiting.name]; }} />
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

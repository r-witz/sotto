<script lang="ts">
// Browsers ask again before a page may read a folder it was given earlier, and some forget the folder altogether. Both need a click.
import { pick } from 'sotto';
import { library } from '$/backend/library.svelte';
import { folderAllowAccess, folderNotAllowed, sourceChooseFolders } from '$/shared/texts';

const waiting = $derived(library.folders.find(({ state }) => state === 'waits' || state === 'choose'));

async function allow() {
  const { api } = library;
  if (waiting!.state === 'waits') return api.allowFolder(waiting!.name);
  const folder = await pick();
  if (folder) await api.addFolder(folder);
}
</script>

{#if waiting}
  <div class="notice" role="status"><span class="cut">{waiting.name}: {folderNotAllowed}</span><button type="button" onclick={allow}>{waiting.state === 'waits' ? folderAllowAccess : sourceChooseFolders}</button></div>
{/if}

<style>
  .notice {
    position: absolute; z-index: 5; right: var(--bar-margin); bottom: calc(var(--toast-bottom) - 8px + var(--safe-bottom)); max-width: calc(100% - 2 * var(--bar-margin)); height: var(--toast); padding: 0 var(--toast-padding);
    border-radius: var(--toast-radius); display: flex; align-items: center; gap: 16px; white-space: nowrap; font: var(--type-toast); background: var(--sheet); box-shadow: var(--shadow-menu);
  }
  .notice span { color: var(--text2); }
  button { font: var(--type-toast-action); padding: 10px 0; }
</style>

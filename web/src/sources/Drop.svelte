<script lang="ts">
// A folder can be dropped anywhere on the window.
import { dropped } from 'sotto';
import { library } from '$/backend/library.svelte';
import { folderDropHere } from '$/shared/texts';
import Icon from '$/ui/Icon.svelte';
import { add } from './folders.svelte';

let over = $state.raw(false);

/** A browser tells the type of a file while it is over the window, but not whether something without a type is a folder. Safari tells nothing. */
const mayBeFolder = ({ dataTransfer: data }: DragEvent) =>
  data!.types.includes('Files') && (!data!.items.length || [...data!.items].some(({ kind, type }) => kind === 'file' && (!type || type === 'application/x-moz-file')));

function drag(event: DragEvent) {
  if (!event.dataTransfer?.types.includes('Files')) return;
  event.preventDefault(); // otherwise the browser leaves the app and opens the file
  over = event.type !== 'dragleave' ? mayBeFolder(event) : event.relatedTarget !== null && over;
}
async function drop(event: DragEvent) {
  if (!event.dataTransfer?.types.includes('Files')) return;
  event.preventDefault();
  over = false;
  if (library.status === 'ready') await add(await dropped(event));
}
</script>

<svelte:window ondragenter={drag} ondragover={drag} ondragleave={drag} ondrop={drop} />
{#if over}<div class="drop"><div><Icon name="folder" size={40} />{folderDropHere}</div></div>{/if}

<style>
  .drop { position: fixed; z-index: 70; inset: 0; padding: var(--drop-inset); background: rgb(0 0 0 / var(--drop-scrim-opacity)); pointer-events: none; }
  /* White in both themes, because the ground is black in both. */
  .drop div {
    height: 100%; border-radius: var(--drop-radius); display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 14px; color: #fff; box-shadow: inset 0 0 0 2px rgb(255 255 255 / .5);
    font: var(--type-section-title); letter-spacing: var(--tracking-section-title);
  }
</style>

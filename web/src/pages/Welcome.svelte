<script lang="ts">
// The first page, as long as there is no music.
import { dropped, pick, type Folder } from 'sotto';
import { library } from '$/backend/library.svelte';
import { welcomeChooseFolder, welcomeTitle } from '$/shared/texts';
import Button from '$/ui/Button.svelte';

const add = async (folders: (Folder | null)[]) => { for (const folder of folders) if (folder) await library.api.addFolder(folder); };
</script>

<svelte:window ondragover={(event) => event.preventDefault()} ondrop={async (event) => { event.preventDefault(); await add(await dropped(event)); }} />

<main>
  <h1>{welcomeTitle}</h1>
  <Button icon="folder" onclick={async () => add([await pick()])}>{welcomeChooseFolder}</Button>
</main>

<style>
  main { position: relative; height: 100%; padding: 24px; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 32px; text-align: center; }
  h1 { font: var(--type-welcome-title); letter-spacing: var(--tracking-welcome-title); word-spacing: var(--words-welcome-title); white-space: pre-line; }
</style>

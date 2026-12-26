<script lang="ts">
// The folders on this device that have music in them.
import type { FolderState } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Button from '$/ui/Button.svelte';
import Card from '$/ui/Card.svelte';
import IconButton from '$/ui/IconButton.svelte';
import Row from '$/ui/Row.svelte';
import { choose, folders, remove } from './folders.svelte';
import Reading from './Reading.svelte';

let { tracks }: { tracks: number } = $props();

/** What is to be said about a folder, unless all is well. */
const says: Partial<Record<FolderState['state'], string>> = { waits: text.folderNotAllowed, choose: text.folderNotAllowed, reads: text.scanRunning, missing: text.folderNotFound };
</script>

<Card title={text.folderTitle}>
  <Reading {tracks} />
  {#each folders.shown as { name, state } (name)}
    <Row icon="folder" title={name} detail={says[state]} bad={state !== 'reads'}>
      {#if state === 'waits'}<Button look="small" onclick={() => library.api.allowFolder(name)}>{text.webFolderAllow}</Button>
      {:else if state === 'choose' || state === 'missing'}<Button look="small" onclick={choose}>{text.webFolderChoose}</Button>{/if}
      <IconButton icon="close" look="row" label={text.folderRemove(name)} onclick={() => remove(name)} />
    </Row>
  {/each}
  <Row icon="plus" title={text.folderAdd} onclick={choose} />
  {#if library.scan.unreadable}<Row title={text.scanUnreadable(library.scan.unreadable)} />{/if}
</Card>

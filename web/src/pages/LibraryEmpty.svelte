<script lang="ts">
// Why there is nothing on a page of the library.
import { Filter } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Empty from '$/ui/Empty.svelte';
import type { Tools } from './tools.svelte';
let { tools }: { tools: Tools } = $props();
</script>

{#if tools.find}<Empty title={text.libraryNoAlbums} detail={text.libraryTryFewerWords} />
{:else if tools.filter !== Filter.NONE}<Empty title={text.libraryNoAlbums} detail={text.libraryNoFilterMatch} />
{:else if library.scan.running || library.folders.some(({ state }) => state === 'reads')}<Empty title={library.scan.total ? text.scanReading(library.scan.done, library.scan.total) : text.scanRunning} detail={text.scanWaitingForFirst} />
{:else}<Empty title={text.scanNothingFound} detail={text.scanNothingFoundDetail} />{/if}

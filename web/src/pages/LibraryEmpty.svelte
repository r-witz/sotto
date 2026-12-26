<script lang="ts">
// Why there is nothing on Home or on a page of the library.
import { Filter, Source } from 'sotto';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';
import Scanning from '$/shell/Scanning.svelte';
import { more } from '$/app/more.svelte';
import Button from '$/ui/Button.svelte';
import Empty from '$/ui/Empty.svelte';
import type { Tools } from './tools.svelte';
let { tools, none = '' }: { /** Not on Home. */ tools?: Tools; none?: string } = $props();
</script>

{#if tools?.find}<Empty title={none} detail={text.libraryTryFewerWords} />
{:else if tools && tools.filter !== Filter.NONE}<Empty title={none} detail={text.libraryNoFilterMatch} />
{:else if library.scan.running || library.folders.some(({ state }) => state === 'reads')}<Scanning />
{:else if library.source.type > Source.LOCAL}<Empty title={text.scanEmptyLibrary} />
{:else}<Empty title={text.scanNothingFound}><Button onclick={async () => { void (await more.load()).choose(); }}>{text.welcomeChooseFolder}</Button></Empty>{/if}

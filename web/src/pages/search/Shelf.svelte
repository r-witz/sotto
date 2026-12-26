<script lang="ts">
import { layout } from '$/app/layout.svelte';
import { router } from '$/app/router.svelte';
import AlbumTile from '$/ui/AlbumTile.svelte';
import Section from '$/ui/Section.svelte';
import VirtualGrid from '$/ui/VirtualGrid.svelte';
import Head from './Head.svelte';
import type { ShelfData } from './shelf';
let { data }: { data: ShelfData } = $props();
</script>

<Head />
<Section title={router.title} tight />
<VirtualGrid count={data.albums.count} label={router.title} words={layout.phone ? 45 : 48} onnear={(from, to) => data.albums.ahead(from, to)}>
  {#snippet item(index, width, reach)}
    {const album = $derived(data.albums.at(index))}
    {#if album}<AlbumTile {album} {width} {reach} />{/if}
  {/snippet}
</VirtualGrid>

<script lang="ts">
import { Sort, type Album } from 'sotto';
import { layout } from '$/app/layout.svelte';
import type { Rows } from '$/backend/rows.svelte';
import { countAlbums, libraryFindInAlbums, librarySortAdded, librarySortArtist, librarySortTitle, librarySortYear, navAlbums } from '$/shared/texts';
import AlbumTile from '$/ui/AlbumTile.svelte';
import LibraryHead from './LibraryHead.svelte';
import LibraryEmpty from './LibraryEmpty.svelte';
import VirtualGrid from '$/ui/VirtualGrid.svelte';
import { tools } from './albums';

let { data }: { data: Rows<Album> } = $props();
const sorts = [
  { sort: Sort.ADDED, text: librarySortAdded }, { sort: Sort.NAME, text: librarySortTitle }, { sort: Sort.ARTIST, text: librarySortArtist }, { sort: Sort.YEAR, text: librarySortYear },
];
/** The height of the two lines under a cover. */
const words = $derived(layout.phone ? 45 : 48);
</script>

<LibraryHead title={navAlbums} detail={countAlbums(data.count)} find={libraryFindInAlbums} {tools} {sorts} />
{#if data.count}
  <VirtualGrid count={data.count} label={navAlbums} {words} onnear={(from, to) => data.ahead(from, to)}>
    {#snippet item(index, width, reach)}
      {const album = $derived(data.at(index))}
      {#if album}<AlbumTile {album} {width} {reach} />{/if}
    {/snippet}
  </VirtualGrid>
{:else}
  <LibraryEmpty {tools} />
{/if}

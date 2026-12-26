<script lang="ts">
import { Kind, Sort, type Album, type Artist, type Mark, type Playlist } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { month } from '$/app/names';
import { newPlaylist } from '$/menus/playlist.svelte';
import { countAlbums, navNewPlaylist } from '$/shared/texts';
import AlbumTile from '$/ui/AlbumTile.svelte';
import ArtistTile from '$/ui/ArtistTile.svelte';
import IconButton from '$/ui/IconButton.svelte';
import PlaylistTile from '$/ui/PlaylistTile.svelte';
import VirtualGrid from '$/ui/VirtualGrid.svelte';
import LibraryEmpty from './LibraryEmpty.svelte';
import LibraryHead from './LibraryHead.svelte';
import type { OverviewData } from './overview';

let { data }: { data: OverviewData } = $props();
const of = $derived(data.of);

let marks = $state.raw<readonly Mark[]>([]);
$effect(() => {
  const { marks: coming } = data;
  void coming.then((come) => { if (coming === data.marks) marks = come; });
});
const letters = $derived(data.sort === Sort.NAME || data.sort === Sort.ARTIST);

/** What the scroll bar says at this place. */
function name(index: number): string {
  const value = marks.findLast((mark) => mark.index <= index)?.value;
  if (!value) return '–';
  if (letters) return String.fromCodePoint(value);
  if (data.sort === Sort.COUNT) return countAlbums(value);
  const album = data.rows.at(index);
  return data.sort === Sort.ADDED && album && 'added' in album ? month(album.added) : String(value);
}
/** Where a letter begins. */
const find = async (letter: string) => (await data.marks).find(({ value }) => String.fromCodePoint(value) === (/\d/.test(letter) ? '#' : letter.toUpperCase()))?.index;
const jump = (letter: string) => (letters ? find(letter) : undefined);
</script>

<LibraryHead {of} count={data.rows.count}>{#if !of.sorts.length}<IconButton icon="plus" look="tool" label={navNewPlaylist} onclick={() => void newPlaylist()} />{/if}</LibraryHead>
{#if data.rows.count}
  <VirtualGrid
    count={data.rows.count} label={of.title} words={layout.size(of.words)} columns={of.columns} gap={of.gap} below={of.below} top={of.top} {name} {jump}
    onnear={(from, to) => data.rows.ahead(from, to)}
  >
    {#snippet item(index, width, reach)}
      {const one = $derived(data.rows.at(index))}
      {#if !one}<!-- on its way -->
      {:else if of.kind === Kind.ALBUM}<AlbumTile album={one as Album} {width} {reach} />
      {:else if of.kind === Kind.ARTIST}<ArtistTile artist={one as Artist} {width} {reach} />
      {:else}<PlaylistTile playlist={one as Playlist} {width} {reach} />{/if}
    {/snippet}
  </VirtualGrid>
{:else}
  <LibraryEmpty tools={of.tools} none={of.none} />
{/if}

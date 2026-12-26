<script lang="ts">
// The covers of a section of Home.
import AlbumTile from '$/ui/AlbumTile.svelte';
import ArtistTile from '$/ui/ArtistTile.svelte';
import PlaylistTile from '$/ui/PlaylistTile.svelte';
import TileRow from '$/ui/TileRow.svelte';
import type { Shelf } from './data';
let { shelf }: { shelf: Shelf } = $props();
</script>

{#if shelf.kind === 'albums'}
  <TileRow items={shelf.rows}>{#snippet item(album, width)}<AlbumTile {album} {width} />{/snippet}</TileRow>
{:else if shelf.kind === 'playlists'}
  <div><TileRow items={shelf.rows}>{#snippet item(playlist, width)}<PlaylistTile {playlist} {width} />{/snippet}</TileRow></div>
{:else}
  <TileRow items={shelf.rows}>{#snippet item(artist, width)}<ArtistTile {artist} {width} plain />{/snippet}</TileRow>
{/if}

<style>
  /* The stack behind the covers looks out at the top. */
  div { padding-top: var(--stack-top); }
</style>

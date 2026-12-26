<script lang="ts">
import { Kind, type Id, type Track } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { library } from '$/backend/library.svelte';
import type { Rows } from '$/backend/rows.svelte';
import { openArtistMenu } from '$/menus/album';
import * as text from '$/shared/texts';
import { albumCover } from '$/shared/tokens';
import AlbumTile from '$/ui/AlbumTile.svelte';
import ArtistTile from '$/ui/ArtistTile.svelte';
import Cover from '$/ui/Cover.svelte';
import Hero from '$/ui/Hero.svelte';
import Section from '$/ui/Section.svelte';
import TileRow from '$/ui/TileRow.svelte';
import TrackRows from '$/ui/TrackRows.svelte';
import VirtualGrid from '$/ui/VirtualGrid.svelte';
import type { ArtistData } from './artist';

let { data }: { data: ArtistData } = $props();
const artist = $derived(data.artist);
const play = (tracks: Rows<Track>, fromId: Id) => (start: number) => void library.api.playTracks(tracks.list.ids, { start, from: Kind.ARTIST, fromId });
</script>

<Hero
  round title={artist.name || text.unknownArtist} kind={Kind.ARTIST} id={artist.id} tracks={artist.tracks}
  lines={[artist.genres, [artist.albums ? text.countAlbums(artist.albums) : '', text.countTracks(artist.tracks)].filter(Boolean).join(', ')]}
  onmenu={(place) => void openArtistMenu(place, artist)}
>
  {#snippet art()}<Cover cover={artist.cover} size={layout.size(albumCover)} round />{/snippet}
</Hero>
{#if data.albums.count || data.most.count < data.alone.count}<!-- otherwise the same tracks follow below -->
  <Section title={text.artistMostPlayed} />
  <TrackRows tracks={data.most} label={text.artistMostPlayed} onplay={play(data.most, artist.id)} />
{/if}
{#if data.albums.count}
  <Section title={text.artistAlbums} />
  <VirtualGrid count={data.albums.count} label={text.artistAlbums} words={layout.phone ? 45 : 48} onnear={(from, to) => data.albums.ahead(from, to)}>
    {#snippet item(index, width, reach)}
      {const album = $derived(data.albums.at(index))}
      {#if album}<AlbumTile {album} {width} {reach} detail={album.year ? String(album.year) : ''} />{/if}
    {/snippet}
  </VirtualGrid>
{/if}
{#if data.alone.count}
  <Section title={text.unknownWithoutAlbum} />
  <TrackRows tracks={data.alone} label={text.unknownWithoutAlbum} onplay={play(data.alone, artist.id)} />
{/if}
{#if data.similar.length}
  <Section title={text.artistSimilar}>
    <TileRow items={data.similar}>{#snippet item(other, width)}<ArtistTile artist={other} {width} plain />{/snippet}</TileRow>
  </Section>
{/if}

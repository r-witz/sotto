<script lang="ts">
import { Kind } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { albumArtist, albumTitle, shortFormat } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openAlbumMenu } from '$/menus/album';
import { length } from '$/shared/format';
import { albumDisc, albumSimilar, countDiscs, countTracks } from '$/shared/texts';
import { albumCover, rowAlbum } from '$/shared/tokens';
import AlbumTile from '$/ui/AlbumTile.svelte';
import Cover from '$/ui/Cover.svelte';
import Hero from '$/ui/Hero.svelte';
import Section from '$/ui/Section.svelte';
import TileRow from '$/ui/TileRow.svelte';
import TrackRow from '$/ui/TrackRow.svelte';
import VirtualList from '$/ui/VirtualList.svelte';
import type { AlbumData } from './album';

let { data }: { data: AlbumData } = $props();
const album = $derived(data.album);
let selected = $state.raw(-1);
</script>

<Hero
  title={albumTitle(album)} kind={Kind.ALBUM} id={album.id} tracks={album.tracks} onmenu={(place) => openAlbumMenu(place, album)}
  lines={[[album.year || '', album.genre, countTracks(album.tracks), album.discs > 1 ? countDiscs(album.discs) : '', length(album.length)].filter(Boolean).join(', '), shortFormat(album.format)]}
>
  {#snippet art()}<Cover cover={album.cover} size={layout.size(albumCover)} />{/snippet}
  {#snippet by()}{#if album.artist}<a href={href('/artist/' + album.artist)}>{albumArtist(album)}</a>{:else}{albumArtist(album)}{/if}{/snippet}
</Hero>

{#each data.discs as disc (disc.from)}
  {#if data.discs.length > 1}<h3>{albumDisc(disc.number)}</h3>{/if}
  <div class="tracks">
    <VirtualList count={disc.to - disc.from} height={layout.size(rowAlbum)} label={data.discs.length > 1 ? albumDisc(disc.number) : albumTitle(album)}>
      {#snippet row(index, reach)}
        {const at = $derived(disc.from + index)}
        {const track = $derived(data.tracks.at(at))}
        <TrackRow {track} short {reach} number={track?.number || ''} selected={selected === at} onselect={() => { selected = at; }} onplay={() => player.play(Kind.ALBUM, album.id, at)} />
      {/snippet}
    </VirtualList>
  </div>
{/each}

{#if data.similar.length}
  <Section title={albumSimilar}>
    <TileRow items={data.similar}>{#snippet item(other, width)}<AlbumTile album={other} {width} />{/snippet}</TileRow>
  </Section>
{/if}

<style>
  .tracks { padding: 0 var(--rows-margin); }
  h3 { height: 46px; display: flex; align-items: flex-end; padding: 0 calc(var(--rows-margin) + 12px) 6px; font: var(--type-menu-heading); color: var(--text2); }
  h3:first-of-type { height: 30px; }
</style>

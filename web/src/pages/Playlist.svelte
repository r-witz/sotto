<script lang="ts">
import { Kind, LIKED } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { playlistTitle } from '$/app/names';
import { player } from '$/backend/player.svelte';
import { openPlaylistMenu } from '$/menus/album';
import { length } from '$/shared/format';
import * as text from '$/shared/texts';
import { albumCover, rowTrack } from '$/shared/tokens';
import Empty from '$/ui/Empty.svelte';
import Hero from '$/ui/Hero.svelte';
import PlaylistCover from '$/ui/PlaylistCover.svelte';
import TrackRow from '$/ui/TrackRow.svelte';
import VirtualList from '$/ui/VirtualList.svelte';
import type { PlaylistData } from './playlist';

let { data }: { data: PlaylistData } = $props();
const playlist = $derived(data.playlist);
const title = $derived(playlistTitle(playlist));
const liked = $derived(playlist.id === LIKED);
let selected = $state.raw(-1);
</script>

<Hero
  {title} kind={Kind.PLAYLIST} id={playlist.id} tracks={playlist.tracks} lines={[[text.countTracks(playlist.tracks), playlist.length ? length(playlist.length) : ''].filter(Boolean).join(', ')]}
  onmenu={(place) => openPlaylistMenu(place, playlist)}
>
  {#snippet art()}<PlaylistCover {playlist} size={layout.size(albumCover)} />{/snippet}
</Hero>

{#if data.tracks.count}
  <div class="tracks">
    <VirtualList count={data.tracks.count} height={layout.size(rowTrack)} label={title} onnear={(from, to) => data.tracks.ahead(from, to)}>
      {#snippet row(index, reach)}
        <TrackRow {reach} track={data.tracks.at(index)} number={index + 1} selected={selected === index} onselect={() => { selected = index; }} onplay={() => player.play(Kind.PLAYLIST, playlist.id, index)} />
      {/snippet}
    </VirtualList>
  </div>
{:else}
  <Empty title={liked ? text.playlistLikedEmpty : text.playlistEmpty} detail={liked ? text.playlistLikedEmptyDetail : text.playlistEmptyDetail} />
{/if}

<style>
  .tracks { padding: 0 var(--rows-margin); }
</style>

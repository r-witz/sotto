<script lang="ts">
import { Kind, type Playlist } from 'sotto';
import { playlistTitle } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openPlaylistMenu } from '$/menus/album';
import { countTracks, spokenPlaylist } from '$/shared/texts';
import PlaylistCover from './PlaylistCover.svelte';
import Tile from './Tile.svelte';

interface Props { playlist: Playlist; width: number; reach?: boolean; /** In the place of the number of tracks. */ detail?: string }
let { playlist, width, reach, detail }: Props = $props();
</script>

<Tile
  title={playlistTitle(playlist)} spoken={spokenPlaylist(playlistTitle(playlist), countTracks(playlist.tracks))} detail={detail ?? countTracks(playlist.tracks)} {width} {reach} current={player.isFrom(Kind.PLAYLIST, playlist.id)}
  href={href('/playlist/' + playlist.id)} onplay={() => player.play(Kind.PLAYLIST, playlist.id)} onmenu={(event) => void openPlaylistMenu({ x: event.clientX, y: event.clientY }, playlist)}
>
  {#snippet art()}<PlaylistCover {playlist} size={width} stack />{/snippet}
</Tile>

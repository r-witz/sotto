<script lang="ts">
import { Kind, type Album } from 'sotto';
import { albumArtist, albumTitle } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openAlbumMenu } from '$/menus/album';
import { spokenAlbum } from '$/shared/texts';
import Tile from './Tile.svelte';

interface Props { album: Album; width: number; reach?: boolean; /** In the place of the artist. */ detail?: string }
let { album, width, reach, detail }: Props = $props();
</script>

<Tile
  cover={album.cover} title={albumTitle(album)} spoken={spokenAlbum(albumTitle(album), albumArtist(album))} detail={detail ?? albumArtist(album)} {width} {reach} current={player.track?.album === album.id}
  href={href('/album/' + album.id)} detailHref={detail === undefined && album.artist ? href('/artist/' + album.artist) : undefined}
  onplay={() => player.play(Kind.ALBUM, album.id)} onmenu={(event) => void openAlbumMenu({ x: event.clientX, y: event.clientY }, album)}
/>

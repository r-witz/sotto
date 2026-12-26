<script lang="ts">
import { Kind, type Album } from 'sotto';
import { albumArtist, albumTitle } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openAlbumMenu } from '$/menus/album';
import Tile from './Tile.svelte';

let { album, width }: { album: Album; width: number } = $props();
</script>

<Tile
  cover={album.cover} title={albumTitle(album)} detail={albumArtist(album)} {width} current={player.track?.album === album.id}
  href={href('/album/' + album.id)} detailHref={album.artist ? href('/artist/' + album.artist) : undefined}
  onplay={() => player.play(Kind.ALBUM, album.id)} onmenu={(event) => void openAlbumMenu({ x: event.clientX, y: event.clientY }, album)}
/>

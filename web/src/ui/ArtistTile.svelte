<script lang="ts">
import type { Artist } from 'sotto';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openArtistMenu } from '$/menus/album';
import { countAlbums, unknownArtist } from '$/shared/texts';
import Tile from './Tile.svelte';

interface Props { artist: Artist; width: number; reach?: boolean; /** Only the name. */ plain?: boolean }
let { artist, width, reach, plain }: Props = $props();
</script>

<Tile
  round cover={artist.cover} title={artist.name || unknownArtist} detail={plain ? '' : countAlbums(artist.albums)} {width} {reach} current={player.track?.artist === artist.id}
  href={href('/artist/' + artist.id)} onmenu={(event) => void openArtistMenu({ x: event.clientX, y: event.clientY }, artist)}
/>

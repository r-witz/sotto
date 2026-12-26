<script lang="ts">
// A large tile for an album, an artist or a playlist, with its name on the cover.
import { Kind, LIKED } from 'sotto';
import { href } from '$/app/router.svelte';
import type { Item } from '$/backend/items';
import { openItemMenu } from '$/menus/item';
import { countTracks, spokenAlbum, spokenArtist, spokenPlaylist } from '$/shared/texts';
import VeiledTile from './VeiledTile.svelte';
let { item, width, still }: { item: Item; width: number; /** It leads nowhere, because it is being moved. */ still?: boolean } = $props();
</script>

<VeiledTile
  spoken={item.playlist ? spokenPlaylist(item.title, countTracks(item.playlist.tracks)) : item.kind === Kind.ARTIST ? spokenArtist(item.title) : spokenAlbum(item.title, item.detail)}
  pictures={item.playlist?.cover ?? [item.cover]} title={item.title} {width} liked={item.kind === Kind.PLAYLIST && item.id === LIKED}
  href={still ? undefined : href(item.path)} onmenu={still ? undefined : (event) => openItemMenu(event, item)}
/>

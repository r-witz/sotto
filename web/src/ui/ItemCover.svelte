<script lang="ts">
// The cover of an album, an artist, a playlist or a track.
import { Kind } from 'sotto';
import type { Item } from '$/backend/items';
import Cover from './Cover.svelte';
import PlaylistCover from './PlaylistCover.svelte';
let { item, size }: { item: Item; size: number } = $props();
</script>

{#if item.playlist}<PlaylistCover playlist={item.playlist} {size} />{:else}<Cover cover={item.cover} {size} round={item.kind === Kind.ARTIST} />{/if}

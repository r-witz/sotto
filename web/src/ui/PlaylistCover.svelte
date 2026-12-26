<script lang="ts">
// The cover of a playlist: four of its covers, or the first one if there are fewer.
import { LIKED, type Playlist } from 'sotto';
import Cover from './Cover.svelte';
import Icon from './Icon.svelte';
import LikedCover from './LikedCover.svelte';
let { playlist, size }: { playlist: Playlist; size: number } = $props();
const four = $derived(playlist.covers >= 4);
</script>

{#if playlist.id === LIKED}<LikedCover />
{:else if !playlist.covers}<span class="none"><Icon name="list" size={Math.round(size * 0.36)} /></span>
{:else}
  <span class={['mosaic', { four }]}>{#each { length: four ? 4 : 1 }, i}<Cover cover={playlist.cover[i]!} size={four ? size / 2 : size} />{/each}</span>
{/if}

<style>
  .mosaic, .none { display: grid; width: 100%; height: 100%; overflow: hidden; border-radius: inherit; background: var(--fill); }
  .four { grid-template-columns: 1fr 1fr; }
  .mosaic > :global(*) { border-radius: 0; }
  .none { place-items: center; color: var(--text3); }
</style>

<script lang="ts">
// The cover of a playlist: four of its covers, or the first one if there are fewer. On a stack two more look out behind it.
import { LIKED, type Playlist } from 'sotto';
import Cover from './Cover.svelte';
import Icon from './Icon.svelte';
import LikedCover from './LikedCover.svelte';
let { playlist, size, stack }: { playlist: Playlist; size: number; stack?: boolean } = $props();
const four = $derived(playlist.covers >= 4);
const behind = $derived([playlist.cover[4] || playlist.cover[1], playlist.cover[5] || playlist.cover[2]].map((cover) => cover || playlist.cover[0] || 0));
</script>

{#if playlist.id === LIKED}<LikedCover />
{:else if !playlist.covers}<span class="none" data-cover><Icon name="music" size={Math.round(size * (size < 200 ? 0.46 : 0.34))} /></span>
{:else}
  <span class={['mosaic', { four }]} data-cover>{#each { length: four ? 4 : 1 }, i}<Cover cover={playlist.cover[i]!} size={four ? size / 2 : size} />{/each}</span>
{/if}
{#if stack && playlist.covers}{#each behind as cover, i (i)}<span class={['plate', { far: i }]}><Cover {cover} {size} /></span>{/each}{/if}

<style>
  .mosaic, .none { display: grid; width: 100%; height: 100%; overflow: hidden; border-radius: inherit; background: var(--fill); }
  .four { grid-template-columns: 1fr 1fr; }
  .mosaic > :global(*) { border-radius: 0; }
  .none { place-items: center; color: var(--text3); }
  .plate {
    --inset: var(--stack-near-inset); position: absolute; z-index: -1; top: calc(0px - var(--stack-near-rise)); left: calc(var(--inset) * 100%); right: calc(var(--inset) * 100%); aspect-ratio: 1;
    border-radius: var(--stack-radius); overflow: hidden; box-shadow: var(--shadow-stack);
  }
  .plate::after { content: ""; position: absolute; inset: 0; background: var(--stack-near); }
  .far { --inset: var(--stack-far-inset); z-index: -2; top: calc(0px - var(--stack-far-rise)); }
  .far::after { background: var(--stack-far); }
</style>

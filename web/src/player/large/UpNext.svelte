<script lang="ts">
// The tracks that come next. They can be moved and taken out.
import type { Track } from 'sotto';
import type { Scroller } from '$/app/scroller.svelte';
import { openTrackMenu } from '$/menus/track';
import { length } from '$/shared/format';
import * as text from '$/shared/texts';
import { rowQueue, rowQueueCover } from '$/shared/tokens';
import Cover from '$/ui/Cover.svelte';
import Empty from '$/ui/Empty.svelte';
import Icon from '$/ui/Icon.svelte';
import IconButton from '$/ui/IconButton.svelte';
import MovableList from '$/ui/MovableList.svelte';
import { queue } from '../queue.svelte';

let { scroller, large }: { scroller: Scroller; large?: boolean } = $props();
const next = $derived(queue.next);
let list = $state.raw<MovableList>();

function openMenu(event: MouseEvent, track: Track, index: number) {
  event.preventDefault();
  const place = queue.watch(index), run = () => { if (place() >= 0) list?.remove(place()); };
  void openTrackMenu({ x: event.clientX, y: event.clientY }, track, [{ icon: 'close', text: text.menuRemoveFromQueue, key: text.menuKeyDelete, run }]);
}
</script>

{#if next?.tracks.length}
  <header><span class="num">{text.countTracks(next.tracks.length)}, {length(next.length)}</span><button type="button" onclick={() => queue.clear()}>{text.playerClearQueue}</button></header>
  <MovableList
    bind:this={list} count={next.tracks.length} height={rowQueue} label={text.playerUpNext} {scroller}
    onnear={(from, to) => queue.ahead(from, to)} onmove={(from, to) => queue.move(from, to)} onremove={(index) => queue.remove(index)}
  >
    {#snippet row(index, reach, remove)}
      {const track = $derived(queue.row(index))}
      {const tabindex = $derived(reach ? 0 : -1)}
      <div class={['row', { large }]} role="presentation" oncontextmenu={track && ((event) => openMenu(event, track, index))}>
        {#if track}
          <button type="button" class="play" {tabindex} aria-label={text.playerPlayTrack(track.title)} onclick={() => queue.go(index)}>
            <span class="art"><Cover cover={track.cover} size={rowQueueCover} /></span>
            <span class="words"><b class="cut">{track.title}</b><small class="cut">{track.artistName}</small></span>
          </button>
          <span class="remove"><IconButton icon="close" look="row" label={text.playerRemoveFromQueue(track.title)} {tabindex} onclick={remove} /></span>
          <button type="button" class="grip" data-grip {tabindex} aria-label={text.playerMoveInQueue(track.title)}><Icon name="grip" size={20} /></button>
        {/if}
      </div>
    {/snippet}
  </MovableList>
{:else if next}
  <Empty title={text.playerNothingUpNext} detail={text.playerNothingUpNextDetail} side />
{/if}

<style>
  header { display: flex; align-items: center; justify-content: space-between; padding: 10px 20px 6px; color: var(--text2); font: var(--type-queue-head); }
  header button { padding: 8px 0; font: var(--type-queue-clear); }
  .row { display: flex; align-items: center; gap: 12px; height: var(--row-queue); padding: 0 8px 0 20px; }
  .play { flex: 1; min-width: 0; height: 100%; display: flex; align-items: center; gap: 12px; }
  .art { width: var(--row-queue-cover); height: var(--row-queue-cover); border-radius: var(--row-queue-cover-radius); overflow: hidden; flex: none; }
  .words { min-width: 0; }
  b { display: block; font: var(--type-queue-title); }
  small { display: block; font: var(--type-queue-detail); color: var(--text2); }
  .remove { margin-right: -8px; opacity: 0; }
  .remove > :global(button) { color: var(--text3); }
  .row:focus-within .remove { opacity: 1; }
  .grip { width: 30px; height: 44px; display: grid; place-items: center; color: var(--text3); cursor: grab; touch-action: none; }
  .grip:active { cursor: grabbing; }
  @media (hover: hover) {
    header button:hover { color: var(--text); }
    .row:hover .remove { opacity: 1; }
    .row:not(.large):hover { background: var(--fill); }
  }
  @media (max-width: 760px) { header { padding: 10px 24px 6px; } .row { padding: 0 12px 0 24px; } .remove { opacity: 1; } }
</style>

<script lang="ts">
// The player on a phone, above the tabs. A swipe sideways goes to the next or the previous track.
import { player } from '$/backend/player.svelte';
import { playerNext, playerPause, playerPlay, playerRegion } from '$/shared/texts';
import { barCover } from '$/shared/tokens';
import Cover from '$/ui/Cover.svelte';
import IconButton from '$/ui/IconButton.svelte';

const track = $derived(player.track);
/** How far a swipe must go, in px. */
const FAR = 56;
let begun: number | null = null;
let moved = $state.raw(0);

function press(event: PointerEvent) { if (!(event.target as Element).closest('button')) begun = event.clientX; }
function move(event: PointerEvent) {
  if (begun === null) return;
  const by = event.clientX - begun;
  if (!moved && Math.abs(by) < 6) return;
  if (!moved) (event.currentTarget as Element).setPointerCapture(event.pointerId);
  moved = by;
}
function release() {
  if (Math.abs(moved) > FAR) { if (moved < 0) player.next(); else player.previous(); }
  begun = null;
  moved = 0;
}
</script>

{#if track}
  <section class="mini" aria-label={playerRegion} onpointerdown={press} onpointermove={move} onpointerup={release} onpointercancel={() => { moved = 0; release(); }}>
    <span class="line"><span style:transform="scaleX({player.state.length ? player.position / player.state.length : 0})"></span></span>
    <span class="art"><Cover cover={track.cover} size={barCover[0]!} /></span>
    <span class="words" style:transform={moved ? `translateX(${moved / 2}px)` : undefined} style:opacity={moved ? Math.max(0.2, 1 - Math.abs(moved) / 180) : undefined}>
      <b class="cut">{track.title}</b><small class="cut">{track.artistName}</small>
    </span>
    <span class="play"><IconButton icon={player.playing ? 'pause' : 'play'} label={player.playing ? playerPause : playerPlay} onclick={() => player.toggle()} /></span>
    <span class="next"><IconButton icon="next" label={playerNext} disabled={!player.state.canNext} onclick={() => player.next()} /></span>
  </section>
{/if}

<style>
  .mini {
    position: relative; margin: 0 var(--bar-margin) var(--bar-bottom); height: var(--bar); padding: 0 6px 0 11px; border-radius: var(--bar-radius); overflow: hidden;
    display: flex; align-items: center; gap: 12px; touch-action: pan-y; background: var(--glass); box-shadow: var(--shadow-bar);
    -webkit-backdrop-filter: blur(var(--mini-blur)) saturate(var(--glass-saturation)); backdrop-filter: blur(var(--mini-blur)) saturate(var(--glass-saturation));
  }
  .line {
    position: absolute; top: 0; left: var(--bar-progress-inset); right: var(--bar-progress-inset); height: var(--bar-progress); border-radius: 1px; overflow: hidden; background: var(--track);
  }
  .line > span { display: block; height: 100%; background: var(--at); transform-origin: 0 50%; }
  .art { width: var(--bar-cover); height: var(--bar-cover); border-radius: var(--bar-cover-radius); overflow: hidden; flex: none; }
  .words { flex: 1; min-width: 0; transition: transform var(--time-press) var(--curve-standard), opacity var(--time-press); }
  b { display: block; font: var(--type-bar-title); }
  small { display: block; font: var(--type-bar-detail); color: var(--text2); }
  .play :global(button) { width: var(--bar-play); height: var(--bar-play); background: var(--play); color: var(--on-play); }
  .play :global(svg) { width: 21px; height: 21px; }
  .next :global(button) { color: var(--text); }
  .next :global(svg) { width: 25px; height: 25px; }
</style>

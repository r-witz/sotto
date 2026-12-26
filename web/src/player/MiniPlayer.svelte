<script lang="ts">
// The player on a phone, above the tabs. A swipe sideways goes to the next or the previous track, a tap opens the large player.
import { follow } from '$/app/drag';
import { player } from '$/backend/player.svelte';
import { playerOpen, playerRegion, playerTitleAndArtist } from '$/shared/texts';
import { barCover } from '$/shared/tokens';
import Cover from '$/ui/Cover.svelte';
import Control from './Control.svelte';
import PlayButton from './PlayButton.svelte';
import { view } from './view.svelte';

const track = $derived(player.track);
/** How far a swipe must go, in px. */
const FAR = 56;
let moved = $state.raw(0);
/** The click that comes after a swipe does not count. */
let swiped = false;

function press(event: PointerEvent) {
  swiped = false;
  follow(event, (now) => { swiped = true; moved = now.clientX - event.clientX; }, (cancelled) => {
    if (!cancelled && Math.abs(moved) > FAR) { if (moved < 0) player.next(); else player.previous(); }
    moved = 0;
  });
}
</script>

{#if track}
  <section class="mini" aria-label={playerRegion}>
    <span class="line"><span style:transform="scaleX({player.state.length ? player.position / player.state.length : 0})"></span></span>
    <button type="button" class="open" aria-label={playerTitleAndArtist(track.title, track.artistName)} title={playerOpen} onpointerdown={press} onclick={() => { if (!swiped) view.open(); }}>
      <span class="art"><Cover cover={track.cover} size={barCover[0]!} /></span>
      <span class="words" style:transform={moved ? `translateX(${moved / 2}px)` : undefined} style:opacity={moved ? Math.max(0.2, 1 - Math.abs(moved) / 180) : undefined}>
        <b class="cut">{track.title}</b><small class="cut">{track.artistName}</small>
      </span>
    </button>
    <PlayButton size={21} />
    <span class="next"><Control what="next" /></span>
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
  .open { flex: 1; min-width: 0; height: 100%; display: flex; align-items: center; gap: 12px; }
  .open:focus-visible { outline-offset: -3px; border-radius: var(--bar-radius); }
  .art { width: var(--bar-cover); height: var(--bar-cover); border-radius: var(--bar-cover-radius); overflow: hidden; flex: none; }
  .words { flex: 1; min-width: 0; transition: transform var(--time-press) var(--curve-standard), opacity var(--time-press); }
  b { display: block; font: var(--type-bar-title); }
  small { display: block; font: var(--type-bar-detail); color: var(--text2); }
  .next :global(button) { color: var(--text); }
  .next :global(svg) { width: 25px; height: 25px; }
</style>

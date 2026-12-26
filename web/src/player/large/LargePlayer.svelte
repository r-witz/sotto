<script lang="ts">
// The large player over the whole window. Next to the cover, or on a phone in its place, it shows what comes next or the lyrics.
import { follow } from '$/app/drag';
import { layout } from '$/app/layout.svelte';
import { shortFormat } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openTrackMenu } from '$/menus/track';
import { length, time, timeLeft } from '$/shared/format';
import * as text from '$/shared/texts';
import { nowCoverMost } from '$/shared/tokens';
import Backdrop from '$/shell/Backdrop.svelte';
import { paint } from '$/shell/paint';
import Cover from '$/ui/Cover.svelte';
import Icon from '$/ui/Icon.svelte';
import IconButton from '$/ui/IconButton.svelte';
import Control from '../Control.svelte';
import { openOutput } from '../output.svelte';
import PlayButton from '../PlayButton.svelte';
import Position from '../Position.svelte';
import { queue } from '../queue.svelte';
import { view } from '../view.svelte';
import Volume from '../Volume.svelte';
import Side from './Side.svelte';

/** A pull this far down closes it, in px. */
const FAR = 110;
/** The space at both sides of the cover on a phone, in px. */
const BESIDE = 68;

const track = $derived(player.track!);
const side = $derived(view.beside);
const left = $derived(queue.next);
let dragged = $state.raw<number | null>(null);
const position = $derived(dragged ?? player.position);
let element: HTMLElement;
/** It begins below the window and moves in. */
let up = $state.raw(false);
let pulled = $state.raw(0);

$effect(() => paint(element, track.cover));
$effect(() => {
  if (!view.large) return;
  const before = document.activeElement as HTMLElement | null;
  void element.offsetHeight; // so that the browser has seen it below
  up = true;
  element.focus({ preventScroll: true });
  return () => { up = false; before?.focus({ preventScroll: true }); };
});

/** On a phone, a finger pulls it down anywhere but on what has a use of its own. */
function pull(event: PointerEvent) {
  if (!layout.phone || (event.target as Element).closest('button, a, [role=slider], .side')) return;
  follow(event, (now) => { pulled = Math.max(0, now.clientY - event.clientY); }, (cancelled) => {
    if (pulled > FAR && !cancelled) view.close();
    pulled = 0;
  });
}
</script>

<!-- svelte-ignore a11y_no_noninteractive_element_interactions (the button and Escape do the same) -->
<section
  class={['player', { up, pulled, beside: side }]} style:transform={pulled ? `translateY(${pulled}px)` : undefined}
  aria-label={text.playerNowPlaying} tabindex="-1" inert={!view.large} onpointerdown={pull} bind:this={element}
>
  <Backdrop cover={track.cover} place="player" />
  <header>
    <IconButton icon="chevron-down" look="glass" label={text.playerClose} onclick={() => view.close()} />
    <div class="from"><h2>{text.playerNowPlaying}</h2><p class="cut">{track.albumTitle}</p></div>
    <div class="tools">
      {#if !layout.phone}<Volume below />{/if}
      <IconButton icon="more" look="glass" label={text.playerMoreFor(track.title)} menu onclick={(event) => void openTrackMenu(event.currentTarget, track)} />
    </div>
  </header>
  <div class="body">
    <div class="lead">
      {#if !layout.phone || !side}<div class="cover"><Cover cover={track.cover} size={layout.phone ? innerWidth - BESIDE : layout.size(nowCoverMost)} /></div>{/if}
      <div class="title">
        <IconButton icon="lyrics" label={text.playerLyrics} pressed={side === 'lyrics'} onclick={() => view.toggle('lyrics')} />
        <div class="words">
          <h1 class="cut">{track.title}</h1>
          {#if track.artist}<a class="cut" href={href('/artist/' + track.artist)}>{track.artistName}</a>{:else}<span class="cut">{track.artistName}</span>{/if}
        </div>
        <Control what="like" />
      </div>
      <div class="position">
        <div class="times num">
          <span>{time(position)}</span>
          <button type="button" aria-label={text.playerOutput} onclick={(event) => void openOutput(event.currentTarget)}>{shortFormat(track.format)}</button>
          <span>{timeLeft(player.state.length - position)}</span>
        </div>
        <Position look="large" onmove={(to) => { dragged = to; }} />
      </div>
      <div class="controls"><Control what="previous" /><PlayButton large /><Control what="next" /></div>
      <div class="foot">
        <Control what="shuffle" />
        <button type="button" class="pill num" aria-pressed={side === 'queue'} onclick={() => view.toggle('queue')}>
          <Icon name="queue" size={18} /><span class="cut">{left?.tracks.length ? text.playerQueueLeft(text.countTracks(left.tracks.length), length(left.length)) : left ? text.playerLastTrack : ''}</span>
        </button>
        <Control what="repeat" />
      </div>
    </div>
    {#if side}{#key side}<div class="side"><Side {side} large /></div>{/key}{/if}
  </div>
</section>

<style>
  .player {
    position: fixed; inset: 0; z-index: 30; display: flex; flex-direction: column; overflow: hidden; background: var(--page); transform: translateY(100%);
    transition: transform var(--time-now-playing) var(--curve-standard); padding: var(--safe-top) 0 var(--safe-bottom);
  }
  .player:focus-visible { outline: none; }
  .up { transform: none; }
  .pulled { transition: none; }
  header, .body { position: relative; z-index: 1; }

  header { flex: none; display: grid; grid-template-columns: 96px minmax(0, 1fr) 96px; align-items: center; padding: 22px 26px 0; }
  header :global(.glass) { --side: var(--now-side-button); }
  .from { text-align: center; }
  h2 { font: var(--type-now-header); }
  p { font: var(--type-now-header-detail); color: var(--text2); }
  .tools { display: flex; justify-content: flex-end; gap: 8px; }

  .body {
    --cover: max(96px, min(42vw, 100vh - 420px, var(--now-cover-most))); flex: 1; min-height: 0; display: grid; grid-template-columns: max(300px, var(--cover)); justify-content: center; align-content: center; padding: 8px 48px 24px;
  }
  .beside .body { --cover: max(96px, min(36vw, 100vh - 440px, var(--now-cover-most))); grid-template-columns: max(300px, var(--cover)) minmax(0, 480px); column-gap: min(7vw, 110px); }
  .side { height: calc(100vh - 150px); align-self: center; }
  .cover { width: var(--cover); height: var(--cover); margin: 0 auto; border-radius: var(--now-cover-radius); box-shadow: var(--shadow-cover-now); }

  .title { display: flex; align-items: center; gap: 12px; margin-top: 26px; }
  .words { flex: 1; min-width: 0; text-align: center; }
  h1 { font: var(--type-now-title); letter-spacing: var(--tracking-now-title); word-spacing: var(--words-now-title); }
  a, .words span { display: block; width: fit-content; max-width: 100%; margin: 0 auto; font: var(--type-now-artist); color: var(--text2); }
  .title :global(.icon-button) { --side: var(--now-side-button); margin: 0 -8px; }
  .title :global([aria-pressed="true"]:not(.on)) { background: var(--round); color: var(--text); }

  .position { margin-top: 14px; }
  .times { display: grid; grid-template-columns: 1fr auto 1fr; align-items: center; font: var(--type-now-time); color: var(--text2); }
  .times span:last-child { text-align: right; }
  .times button { height: 28px; margin: -2px 0; padding: 0 9px; border-radius: 8px; font: var(--type-now-quality); white-space: nowrap; }

  .controls { display: flex; align-items: center; justify-content: center; gap: var(--now-gap); margin-top: 10px; }
  .controls :global(.icon-button) { --side: var(--now-button); --glyph: var(--now-button-icon); color: var(--text); }

  .foot { display: flex; align-items: center; justify-content: space-between; gap: 12px; margin: 18px -6px 0; }
  .foot :global(.icon-button) { --side: var(--now-side-button); }
  .pill {
    display: flex; align-items: center; justify-content: center; gap: 10px; min-width: 0; height: var(--now-pill); padding: 0 20px; border-radius: calc(var(--now-pill) / 2); font: var(--type-now-pill);
    background: var(--round); box-shadow: var(--shadow-round); -webkit-backdrop-filter: blur(var(--round-blur)); backdrop-filter: blur(var(--round-blur));
  }
  .pill:focus-visible { border-radius: calc(var(--now-pill) / 2); }
  .pill[aria-pressed="true"] { background: var(--text); color: var(--page); }
  @media (hover: hover) { a:hover { color: var(--text); } .times button:hover { background: var(--fill); color: var(--text); } }

  @media (max-width: 760px) {
    .player { touch-action: none; }
    header { grid-template-columns: 44px minmax(0, 1fr) 44px; padding: 8px 16px 0; }
    header :global(.glass) { --side: var(--header-icon); }
    .body, .beside .body { --cover: min(100vw - 68px, 100dvh - var(--safe-top) - var(--safe-bottom) - 420px); display: flex; flex-direction: column; justify-content: space-between; padding: 14px 24px 12px; }
    .lead { display: contents; }
    .cover { flex: none; margin: auto; }
    /* It takes the place of the cover, above the title. */
    .side { order: -1; flex: 1; height: auto; min-height: 0; align-self: stretch; margin: 0 -24px; }
    .title { flex: none; margin-top: 14px; }
    .controls { margin-top: 8px; }
    .foot { margin: 14px -6px 0; }
    .pill { flex: 1; }
  }
</style>

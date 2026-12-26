<script lang="ts">
// The player at the bottom of a wide window.
import { Repeat } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { shortFormat } from '$/app/names';
import { href } from '$/app/router.svelte';
import { isLiked, toggleLike } from '$/backend/likes.svelte';
import { player } from '$/backend/player.svelte';
import { openTrackMenu } from '$/menus/track';
import { time, timeLeft } from '$/shared/format';
import * as text from '$/shared/texts';
import { barCover } from '$/shared/tokens';
import Cover from '$/ui/Cover.svelte';
import Icon from '$/ui/Icon.svelte';
import IconButton from '$/ui/IconButton.svelte';
import { openMenu } from '$/ui/overlay.svelte';
import { outputName } from './path';
import Position from './Position.svelte';
import SoundPath from './SoundPath.svelte';
import Volume from './Volume.svelte';

const track = $derived(player.track);
const liked = $derived(track !== null && isLiked(track));
/** Where the line is being dragged to. */
let dragged = $state<number | null>(null);
const position = $derived(dragged ?? player.position);
const repeat = $derived({ [Repeat.OFF]: text.playerRepeatOff, [Repeat.ALL]: text.playerRepeatAll, [Repeat.ONE]: text.playerRepeatOne }[player.state.repeat]);
</script>

<section class="bar" aria-label={text.playerRegion} oncontextmenu={(event) => { if (!track) return; event.preventDefault(); void openTrackMenu({ x: event.clientX, y: event.clientY }, track); }}>
  <div class="now">
    {#if track}
      <span class="art"><Cover cover={track.cover} size={layout.size(barCover)} /></span>
      <div class="words">
        <b class="title cut">{track.title}</b>
        {#if track.artist}<a class="artist cut" href={href('/artist/' + track.artist)}>{track.artistName}</a>{:else}<span class="artist cut">{track.artistName}</span>{/if}
      </div>
      <IconButton icon={liked ? 'heart-fill' : 'heart'} label={liked ? text.playerLiked : text.playerLike} on={liked} aria-pressed={liked} onclick={() => toggleLike(track)} />
    {:else}
      <span class="nothing">{text.playerNothingPlaying}</span>
    {/if}
  </div>

  <div class="edge"><Position look="edge" onmove={(to) => { dragged = to; }} /></div>

  <div class="controls">
    <span class="time num">{track ? time(position) : ''}</span>
    <span class="extra"><IconButton icon="shuffle" label={text.playerShuffle} on={player.state.shuffle} aria-pressed={player.state.shuffle} onclick={() => player.toggleShuffle()} /></span>
    <IconButton icon="previous" label={text.playerPrevious} disabled={!player.state.canPrevious && !track} onclick={() => player.previous()} />
    <button type="button" class="play" aria-label={player.playing ? text.playerPause : text.playerPlay} disabled={!track} onclick={() => player.toggle()}><Icon name={player.playing ? 'pause' : 'play'} size={19} /></button>
    <IconButton icon="next" label={text.playerNext} disabled={!player.state.canNext} onclick={() => player.next()} />
    <span class="extra"><IconButton icon={player.state.repeat === Repeat.ONE ? 'repeat-one' : 'repeat'} label={repeat} on={player.state.repeat !== Repeat.OFF} onclick={() => player.nextRepeat()} /></span>
    <span class="time num">{track ? timeLeft(player.state.length - position) : ''}</span>
  </div>

  <div class="end">
    {#if track}
      <button
        type="button" class="output num" title={text.playerOutput} aria-haspopup="menu" aria-label={text.playerOutputNow(outputName(), shortFormat(track.format))}
        onclick={(event) => openMenu(event.currentTarget, { label: text.playerOutput, intro: SoundPath, items: [] })}
      >
        <Icon name={layout.phone ? 'phone' : 'laptop'} />
        <span><b class="cut">{outputName()}</b><small>{shortFormat(track.format)}</small></span>
      </button>
    {/if}
    <Volume />
  </div>
</section>

<style>
  .bar {
    position: absolute; left: var(--bar-margin); right: var(--bar-margin); bottom: var(--bar-bottom); height: var(--bar); padding: 0 18px 0 13px; border-radius: var(--bar-radius);
    display: grid; grid-template-columns: minmax(0, 1fr) auto minmax(0, 1fr); gap: 28px; align-items: center; background: var(--glass); box-shadow: var(--shadow-bar);
    -webkit-backdrop-filter: blur(var(--glass-blur)) saturate(var(--glass-saturation)); backdrop-filter: blur(var(--glass-blur)) saturate(var(--glass-saturation));
  }
  .now { display: flex; align-items: center; gap: 12px; min-width: 0; }
  .art { width: var(--bar-cover); height: var(--bar-cover); border-radius: var(--bar-cover-radius); overflow: hidden; flex: none; }
  .words { min-width: 0; }
  .title { display: block; font: var(--type-bar-title); }
  .artist { display: block; width: fit-content; max-width: 100%; color: var(--text2); font: var(--type-bar-detail); }
  .nothing { color: var(--text3); padding-left: 9px; }
  .edge { position: absolute; left: var(--bar-progress-inset); right: var(--bar-progress-inset); top: -12px; }
  .controls { display: flex; align-items: center; gap: 6px; }
  .time { width: 40px; margin: 0 8px; color: var(--text2); font: var(--type-bar-time); }
  .time:first-child { margin-left: 0; text-align: right; }
  .time:last-child { margin-right: 0; }
  .play {
    width: var(--bar-play); height: var(--bar-play); margin: 0 6px; border-radius: 50%; display: grid; place-items: center; flex: none; background: var(--play); color: var(--on-play);
    transition: transform var(--time-play-press) var(--curve-standard), background-color var(--time-accent), color var(--time-accent);
  }
  .play:active { transform: scale(var(--play-press-scale)); }
  .play:focus-visible { border-radius: 50%; }
  .play:disabled { opacity: var(--off-opacity); pointer-events: none; }
  .end { display: flex; align-items: center; justify-content: flex-end; gap: 10px; min-width: 0; }
  .output { display: flex; align-items: center; gap: 10px; height: var(--output-button); padding: 0 12px 0 10px; border-radius: var(--output-button-radius); min-width: 0; }
  .output > :global(svg) { color: var(--text2); }
  .output > span { min-width: 0; }
  .output b { display: block; font: var(--type-output-title); max-width: 112px; }
  .output small { display: block; color: var(--text2); font: var(--type-output-detail); white-space: nowrap; }
  @media (hover: hover) {
    a.artist:hover { color: var(--text); text-decoration: underline; text-underline-offset: 2px; }
    .play:hover { background: var(--play-hover); transform: scale(var(--play-hover-scale)); }
    .play:hover:active { transform: scale(var(--play-press-scale)); }
    .output:hover { background: var(--fill); }
  }
  @container main (max-width: 1010px) { .bar { gap: 16px; } }
  @container main (max-width: 820px) { .output > span { display: none; } .output { padding: 0 10px; } }
  @container main (max-width: 640px) { .time, .extra { display: none; } .bar { gap: 12px; } }
</style>

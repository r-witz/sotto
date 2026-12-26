<script lang="ts">
// The player at the bottom of a wide window.
import { layout } from '$/app/layout.svelte';
import { shortFormat } from '$/app/names';
import { href } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { openTrackMenu } from '$/menus/track';
import { time, timeLeft } from '$/shared/format';
import * as text from '$/shared/texts';
import { barCover } from '$/shared/tokens';
import Cover from '$/ui/Cover.svelte';
import Icon from '$/ui/Icon.svelte';
import IconButton from '$/ui/IconButton.svelte';
import Control from './Control.svelte';
import { openOutput } from './output.svelte';
import { outputName } from './path';
import PlayButton from './PlayButton.svelte';
import Position from './Position.svelte';
import { view } from './view.svelte';
import Volume from './Volume.svelte';

const track = $derived(player.track);
/** Where the line is being dragged to. */
let dragged = $state.raw<number | null>(null);
const position = $derived(dragged ?? player.position);
</script>

<section class="bar" aria-label={text.playerRegion} oncontextmenu={(event) => { if (!track) return; event.preventDefault(); void openTrackMenu({ x: event.clientX, y: event.clientY }, track); }}>
  <div class="now">
    {#if track}
      <button type="button" class="art" aria-label={text.playerOpen} onclick={() => view.open()}><Cover cover={track.cover} size={layout.size(barCover)} /></button>
      <div class="words">
        <b class="title cut">{track.title}</b>
        {#if track.artist}<a class="artist cut" href={href('/artist/' + track.artist)}>{track.artistName}</a>{:else}<span class="artist cut">{track.artistName}</span>{/if}
      </div>
      <Control what="like" />
    {:else}
      <span class="nothing">{text.playerNothingPlaying}</span>
    {/if}
  </div>

  <div class="edge"><Position look="edge" onmove={(to) => { dragged = to; }} /></div>

  <div class="controls">
    <span class="time num">{track ? time(position) : ''}</span>
    <span class="extra"><Control what="shuffle" /></span>
    <Control what="previous" />
    <span class="play"><PlayButton size={19} /></span>
    <Control what="next" />
    <span class="extra"><Control what="repeat" /></span>
    <span class="time num">{track ? timeLeft(player.state.length - position) : ''}</span>
  </div>

  <div class="end">
    {#if track}
      <button
        type="button" class="output num" title={text.playerOutput} aria-haspopup="menu" aria-label={text.playerOutputNow(outputName(), shortFormat(track.format))}
        onclick={(event) => openOutput(event.currentTarget)}
      >
        <Icon name={layout.phone ? 'phone' : 'laptop'} />
        <span><b class="cut">{outputName()}</b><small>{shortFormat(track.format)}</small></span>
      </button>
    {/if}
    <Volume />
    <IconButton icon="queue" label={text.playerUpNextAndLyrics} on={view.panel} expanded={view.panel} onclick={() => view.togglePanel()} />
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
  .art:focus-visible { border-radius: var(--bar-cover-radius); }
  .words { min-width: 0; }
  .title { display: block; font: var(--type-bar-title); }
  .artist { display: block; width: fit-content; max-width: 100%; color: var(--text2); font: var(--type-bar-detail); }
  .nothing { color: var(--text3); padding-left: 9px; }
  .edge { position: absolute; left: var(--bar-progress-inset); right: var(--bar-progress-inset); top: -12px; }
  .controls { display: flex; align-items: center; gap: 6px; }
  .time { width: 40px; margin: 0 8px; color: var(--text2); font: var(--type-bar-time); }
  .time:first-child { margin-left: 0; text-align: right; }
  .time:last-child { margin-right: 0; }
  .play { margin: 0 6px; }
  .end { display: flex; align-items: center; justify-content: flex-end; gap: 10px; min-width: 0; }
  .output { display: flex; align-items: center; gap: 10px; height: var(--output-button); padding: 0 12px 0 10px; border-radius: var(--output-button-radius); min-width: 0; }
  .output > :global(svg) { color: var(--text2); }
  .output > span { min-width: 0; }
  .output b { display: block; font: var(--type-output-title); max-width: 112px; }
  .output small { display: block; color: var(--text2); font: var(--type-output-detail); white-space: nowrap; }
  @media (hover: hover) {
    a.artist:hover { color: var(--text); text-decoration: underline; text-underline-offset: 2px; }
    .output:hover { background: var(--fill); }
  }
  @container main (max-width: 1010px) { .bar { gap: 16px; } }
  @container main (max-width: 820px) { .output > span { display: none; } .output { padding: 0 10px; } }
  @container main (max-width: 640px) { .time, .extra { display: none; } .bar { gap: 12px; } }
</style>

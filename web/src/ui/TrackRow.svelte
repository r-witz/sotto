<script lang="ts">
// A track in a list. On an album the number and the title are enough; elsewhere it also has its cover, artist, album and quality.
import type { Track } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { artistOf, shortFormat } from '$/app/names';
import { href } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { isLiked, toggleLike } from '$/backend/likes.svelte';
import { player } from '$/backend/player.svelte';
import { openTrackMenu } from '$/menus/track';
import { time } from '$/shared/format';
import { playerLike, playerLiked, playerMoreFor, playlistMoveTrack, playlistRemoveTrack, problemFileMissing, spokenLiked, spokenNotHere, spokenTrack } from '$/shared/texts';
import { rowCover } from '$/shared/tokens';
import Bars from './Bars.svelte';
import Cover from './Cover.svelte';
import Icon from './Icon.svelte';
import IconButton from './IconButton.svelte';
import Marked from './Marked.svelte';
import { say, type MenuItem } from './overlay.svelte';

interface Props {
  track: Track | undefined;
  number: number | string;
  /** On the page of its album. */
  short?: boolean;
  /** Pressed once on a wide window. A second press plays it. */
  selected?: boolean;
  /** The Tab key stops at the buttons. */
  reach?: boolean;
  /** What was searched for. It is bold where it stands in the name of the artist. */
  query?: string;
  /** What its menu has besides the usual. */
  extra?: MenuItem[];
  onselect?(): void;
  onplay(): void;
  /** While its playlist is edited: the row has a cross, and does not play. */
  onremove?(): void;
  /** The same: it has a handle, which the list follows. */
  movable?: boolean;
}
let { track, number, short = false, selected = false, reach = false, query, extra, onselect, onplay, onremove, movable }: Props = $props();

const current = $derived(track !== undefined && player.state.track === track.id);
const liked = $derived(track !== undefined && isLiked(track));
const away = $derived(track !== undefined && (track.gone || (library.offline && !track.here)));
const tabindex = $derived(reach ? 0 : -1);
/** On a phone the row has no number, and its title plays it. */
const bare = $derived(!short && layout.phone);
/** The whole row for a screen reader. It is said once, by the button that plays it. */
const spoken = $derived(track && [spokenTrack(track.title, artistOf(track), time(track.length)), liked ? spokenLiked : '', away ? spokenNotHere : ''].filter(Boolean).join(', '));
const play = () => (track!.gone ? say(problemFileMissing(track!.title)) : onplay());
const press = () => (current ? player.toggle() : play());
const menu = (event: MouseEvent, place: Element | { x: number; y: number }) => { event.preventDefault(); if (track) openTrackMenu(place, track, extra); };
</script>

<div
  class={['track', short ? 'short' : 'full', { current, selected, away, movable, edited: onremove }]}
  role="presentation"
  oncontextmenu={(event) => onremove ? event.preventDefault() : menu(event, { x: event.clientX, y: event.clientY })}
>
  {#if track}
    <button type="button" class="number num" {tabindex} disabled={onremove !== undefined} aria-label={spoken} aria-current={current} onclick={press}>
      {#if current}<span class="bars"><Bars /></span>{:else}<span class="digits">{number}</span>{/if}
      <span class="symbol"><Icon name={current && player.playing ? 'pause' : 'play'}/></span>
    </button>
    <button type="button" class="title" tabindex="-1" aria-label={bare ? spoken : undefined} aria-hidden={!bare} disabled={onremove !== undefined} onclick={() => (layout.phone ? press() : onselect?.())} ondblclick={() => { if (!layout.phone) play(); }}>
      {#if !short}<span class="art"><Cover cover={track.cover} size={layout.size(rowCover)} /></span>{/if}
      <span class="words"><b class="cut">{track.title}</b>{#if !short && layout.phone}<small class="cut">{artistOf(track)}</small>{/if}</span>
    </button>
    {#if !short && !layout.phone}
      {#if track.artist}<a class="cell cut" tabindex="-1" aria-hidden="true" href={href('/artist/' + track.artist)}><Marked text={track.artistName} {query} /></a>{:else}<span class="cell cut" aria-hidden="true">{artistOf(track)}</span>{/if}
      {#if track.album}<a class="cell album cut" tabindex="-1" aria-hidden="true" href={href('/album/' + track.album)}>{track.albumTitle}</a>{:else}<span class="cell album"></span>{/if}
      <span class="cell quality num" aria-hidden="true">{shortFormat(track.format)}</span>
    {/if}
    <span class="tools">
      {#if onremove}<IconButton icon="close" look="row" label={playlistRemoveTrack(track.title)} {tabindex} onclick={onremove} />
      {:else}
      {#if !layout.phone}
        <IconButton icon={liked ? 'heart-fill' : 'heart'} look="row" label={liked ? playerLiked : playerLike} on={liked} pressed={liked} {tabindex} onclick={() => toggleLike(track)} />
      {/if}
      <IconButton icon="more" look="row" label={playerMoreFor(track.title)} menu {tabindex} onclick={(event) => menu(event, event.currentTarget)} />
      {/if}
    </span>
    {#if movable}<button type="button" class="grip" data-grip {tabindex} aria-label={playlistMoveTrack(track.title)}><Icon name="grip" /></button>
    {:else if short || !layout.phone}<span class="length num" aria-hidden="true">{time(track.length)}</span>{/if}
  {/if}
</div>

<style>
  .track { display: grid; align-items: center; gap: 0 14px; height: var(--row-track); padding: 0 12px; border-radius: var(--row-radius); }
  .short { grid-template-columns: var(--row-number) minmax(0, 1fr) auto 48px; height: var(--row-album); }
  .full { grid-template-columns: var(--row-number) minmax(0, 1.7fr) minmax(0, 1fr) minmax(0, 1.1fr) 100px auto 48px; }
  .selected { background: var(--row-on); }
  .number { width: 100%; height: 36px; display: grid; place-items: center; color: var(--text3); font: var(--type-track-time); }
  .number > span { grid-area: 1 / 1; }
  .symbol { visibility: hidden; color: var(--text); }
  .symbol :global(svg) { width: 18px; height: 18px; }
  .title { min-width: 0; display: flex; align-items: center; gap: 12px; }
  .art { width: var(--row-cover); height: var(--row-cover); border-radius: var(--row-cover-radius); overflow: hidden; flex: none; }
  .words { min-width: 0; }
  b { display: block; font: var(--type-track-title); letter-spacing: var(--tracking-track-title); }
  small { display: block; font: var(--type-track-detail); color: var(--text2); }
  .current b { color: var(--tt); }
  .away { opacity: var(--off-opacity); }
  .cell { color: var(--text2); min-width: 0; font: var(--type-track-detail); }
  .quality { white-space: nowrap; }
  .length { color: var(--text2); font: var(--type-track-time); text-align: right; }
  .tools { display: flex; justify-content: flex-end; width: calc(2 * var(--row-button)); opacity: 0; }
  .track:focus-within .tools, .tools:has(:global(.on)) { opacity: 1; }
  .number:focus-visible .symbol { visibility: visible; }
  .number:focus-visible :is(.digits, .bars) { visibility: hidden; }
  .edited .tools { opacity: 1; }
  .edited :is(.number, .title, .cell) { pointer-events: none; }
  .movable { cursor: grab; }
  .grip { width: 40px; height: 36px; margin-right: -10px; justify-self: end; display: grid; place-items: center; color: var(--text3); cursor: grab; touch-action: none; }
  @media (hover: hover) {
    .track:hover { background: var(--row-on); }
    .track:hover .tools { opacity: 1; }
    .track:not(.edited):hover .symbol { visibility: visible; }
    .track:not(.edited):hover :is(.digits, .bars) { visibility: hidden; }
    a.cell:hover { color: var(--text); }
  }
  @container main (max-width: 900px) {
    .full { grid-template-columns: var(--row-number) minmax(0, 1.5fr) minmax(0, 1fr) auto 48px; }
    .album, .quality { display: none; }
  }
  @media (max-width: 760px) {
    .track { padding: 0 0 0 12px; }
    .track:is(:hover, .selected) { background: none; }
    .track:active { background: var(--fill); }
    .short { grid-template-columns: var(--row-number) minmax(0, 1fr) auto auto; gap: 0 12px; }
    .full { grid-template-columns: minmax(0, 1fr) auto; gap: 0 4px; }
    .full .number, .symbol { display: none; }
    .number { height: auto; align-self: stretch; }
    .title { align-self: stretch; }
    .tools { width: auto; opacity: 1; }
    .short .tools { order: 1; margin-left: -10px; }
    .edited.full { grid-template-columns: minmax(0, 1fr) auto 40px; }
    .edited .tools { margin-right: -4px; }
    .grip { height: 44px; margin-right: 0; }
  }
</style>

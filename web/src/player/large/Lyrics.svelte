<script lang="ts">
// The lyrics. The line that is sung now is bright and stays in view, and a press on a line goes there.
import type { Lyrics } from 'sotto';
import type { Scroller } from '$/app/scroller.svelte';
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { playerNoLyrics } from '$/shared/texts';
import Bars from '$/ui/Bars.svelte';

let { scroller, large }: { scroller: Scroller; large?: boolean } = $props();
/** Shorter waits are not shown, in ms. */
const PATIENCE = 400;
/** Whoever scrolls by hand is left alone for so many ms. */
const REST = 4000;
/** Where the line stands in the height of the window. */
const PLACE = 0.36;

/** null: there are none. undefined: not known yet. */
let lyrics = $state.raw<Lyrics | null>();
let waits = $state.raw(false);
let element: HTMLElement;
let scrolled = -REST;
let settled = false;

const id = $derived(player.track?.id ?? 0);
$effect(() => {
  const track = id;
  let gone = false;
  const read = async () => {
    const now = await library.api.lyrics(track).catch(() => null);
    if (gone) return;
    lyrics = now;
    waits = settled = false;
  };
  const timer = setTimeout(() => { if (lyrics === undefined) waits = true; }, PATIENCE), stop = library.onChange(['lyrics'], read);
  lyrics = undefined;
  void read();
  return () => { gone = true; clearTimeout(timer); stop(); };
});

const current = $derived.by(() => {
  const { position } = player, times = lyrics?.times;
  return times ? times.findLastIndex((time, i) => time <= position && lyrics!.lines[i] !== '') : -1;
});
$effect(() => {
  const line = element.children[current];
  if (!line || !scroller.height || performance.now() - scrolled < REST) return;
  const top = scroller.offsetOf(line) - scroller.height * PLACE;
  if (settled) scroller.glide(top); else scroller.to(top);
  settled = true;
});
const byHand = () => { scrolled = performance.now(); };
</script>

<div class={['lyrics', { large }]} role="presentation" bind:this={element} onwheel={byHand} ontouchmove={byHand}>
  {#if lyrics}
    {#each lyrics.lines as line, i (i)}
      {#if !line}<div class="gap"></div>
      {:else if lyrics.times}<button type="button" class={{ on: i === current }} aria-current={i === current ? 'true' : undefined} onclick={() => { scrolled = -REST; player.seek(lyrics!.times![i]!); }}>{line}</button>
      {:else}<p class="on">{line}</p>{/if}
    {/each}
  {:else if lyrics === null}<p class="none">{playerNoLyrics}</p>
  {:else if waits}<Bars />{/if}
</div>

<style>
  .lyrics { padding: 12px 20px 60px; }
  .gap { height: 20px; }
  button, p { display: block; width: 100%; padding: 6px 0; font: var(--type-lyric); letter-spacing: var(--tracking-lyric); color: var(--text3); transition: color var(--time-lyric); }
  .on { color: var(--text); }
  p { user-select: text; -webkit-user-select: text; }
  .none { padding: 20px 0; font: var(--type-body); letter-spacing: 0; color: var(--text2); }
  @media (hover: hover) { button:hover { color: var(--text2); } .on:hover { color: var(--text); } }
  .large { padding: 38vh 0; }
  .large > :is(button, p:not(.none)) { padding: 7px 0; font: var(--type-lyric-large); letter-spacing: var(--tracking-lyric-large); }
  @media (max-width: 760px) { .large { padding: 26px 24px 120px; } }
</style>

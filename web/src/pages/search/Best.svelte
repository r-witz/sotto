<script lang="ts">
// What fits best: its cover, what it is, and a button to play it.
import { Kind } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { href } from '$/app/router.svelte';
import type { Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { playerPlayThing, searchAlbumBy, searchTrackBy } from '$/shared/texts';
import { bestCover } from '$/shared/tokens';
import Icon from '$/ui/Icon.svelte';
import ItemCover from '$/ui/ItemCover.svelte';

let { item }: { item: Item } = $props();
const detail = $derived(item.kind === Kind.ALBUM ? searchAlbumBy(item.detail) : item.kind === Kind.TRACK ? searchTrackBy(item.detail) : item.detail);
function play() {
  void library.api.rememberSearch(item.kind, item.id);
  if (item.kind === Kind.TRACK) void library.api.playTracks([item.id]); else player.play(item.kind, item.id);
}
</script>

<div class="best" data-tile>
  <a class={['art', { round: item.kind === Kind.ARTIST }]} href={href(item.path)} tabindex="-1" aria-hidden="true"><ItemCover {item} size={layout.size(bestCover)} /></a>
  <a class="words" href={href(item.path)}><b>{item.title}</b><small class="cut">{detail}</small></a>
  <button type="button" aria-label={playerPlayThing(item.title)} onclick={play}><Icon name="play" /></button>
</div>

<style>
  .best { display: grid; grid-template-columns: minmax(0, 1fr) auto; gap: 14px 12px; align-items: center; }
  .art { position: relative; grid-column: 1 / -1; width: 100%; aspect-ratio: 1; border-radius: var(--best-cover-radius); box-shadow: var(--shadow-cover-best); }
  .art::after { content: ""; position: absolute; inset: 0; border-radius: inherit; box-shadow: inset 0 0 0 1px var(--cover-edge); }
  .round { border-radius: 50%; }
  .words { min-width: 0; }
  b {
    display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; line-clamp: 2; overflow: hidden; text-wrap: balance;
    font: var(--type-best-title); letter-spacing: var(--tracking-best-title); word-spacing: var(--words-best-title);
  }
  small { display: block; font: var(--type-body); color: var(--text2); }
  button { width: var(--best-play); height: var(--best-play); border-radius: 50%; display: grid; place-items: center; background: var(--a); color: var(--ona); transition: transform var(--time-press); }
  button :global(svg) { width: 24px; height: 24px; }
  button:active { transform: scale(var(--play-press-scale)); }
  button:focus-visible { border-radius: 50%; }
  @media (max-width: 760px) {
    .best { grid-template-columns: var(--best-cover) minmax(0, 1fr) auto; gap: 14px; padding: 10px 14px 10px 10px; border-radius: 24px; background: var(--card); box-shadow: var(--shadow-card); }
    .art { grid-column: auto; }
  }
</style>

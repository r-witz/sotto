<script lang="ts">
// A cover with a name under it, in a grid. For a screen reader it is one stop, the cover, and the menu has what else it can do.
import type { Snippet } from 'svelte';
import type { Id } from 'sotto';
import Bars from './Bars.svelte';
import Cover from './Cover.svelte';
import Icon from './Icon.svelte';

interface Props {
  cover?: Id;
  /** In the place of the cover. */
  art?: Snippet;
  title: string;
  /** All of it for a screen reader. */
  spoken: string;
  detail: string;
  href: string;
  /** Where the second line leads, if anywhere. */
  detailHref?: string;
  /** In px. */
  width: number;
  round?: boolean;
  /** This is what plays now. */
  current?: boolean;
  /** The Tab key stops here. */
  reach?: boolean;
  onplay?(): void;
  onmenu?(event: MouseEvent): void;
}
let { cover = 0, art, title, spoken, detail, href, detailHref, width, round = false, current = false, reach = true, onplay, onmenu }: Props = $props();
</script>

<div class={['tile', { round }]} data-tile oncontextmenu={onmenu && ((event) => { event.preventDefault(); onmenu(event); })} role="presentation">
  <div class="art">
    <a {href} tabindex={reach ? 0 : -1} aria-label={spoken}>{#if art}{@render art()}{:else}<Cover {cover} size={width} {round} />{/if}</a>
    {#if onplay}<button type="button" class="go" tabindex="-1" aria-hidden="true" onclick={onplay}><Icon name="play" /></button>{/if}
    {#if current && !round}<span class="badge"><Bars /></span>{/if}
  </div>
  <a class="name" {href} tabindex="-1" aria-hidden="true"><span class="cut">{title}</span>{#if current && round}<Bars />{/if}</a>
  {#if detailHref}<a class="detail cut" href={detailHref} tabindex="-1" aria-hidden="true">{detail}</a>{:else}<div class="detail cut" aria-hidden="true">{detail}</div>{/if}
</div>

<style>
  .tile { position: relative; min-width: 0; }
  .art { position: relative; isolation: isolate; }
  .art > a { position: relative; display: block; aspect-ratio: 1; border-radius: var(--cover-radius); box-shadow: var(--shadow-cover); }
  .art > a::after { content: ""; position: absolute; inset: 0; border-radius: inherit; box-shadow: inset 0 0 0 1px var(--cover-edge); pointer-events: none; }
  .name { display: flex; align-items: center; gap: 9px; margin-top: var(--tile-title-gap); font: var(--type-cover-title); }
  .detail { display: block; width: fit-content; max-width: 100%; color: var(--text2); font: var(--type-cover-detail); }
  .round { text-align: center; }
  .round .art > a { border-radius: 50%; }
  .round .name { justify-content: center; margin-top: var(--people-title-gap); font: var(--type-people-title); }
  .round .detail { margin: 0 auto; font: var(--type-people-detail); }
  .go {
    position: absolute; right: 10px; bottom: 10px; width: var(--cover-play-size); height: var(--cover-play-size); border-radius: 50%; display: grid; place-items: center;
    background: var(--cover-play); color: var(--cover-play-icon); box-shadow: var(--shadow-cover-play); opacity: 0; transform: translateY(4px);
    transition: opacity var(--time-play-press), transform var(--time-play-press) var(--curve-standard);
  }
  .go:focus-visible { opacity: 1; transform: none; border-radius: 50%; }
  .badge {
    position: absolute; left: 10px; bottom: 10px; height: var(--badge-height); padding: 0 11px; border-radius: var(--badge-radius); display: flex; align-items: center; pointer-events: none;
    background: var(--badge); box-shadow: var(--shadow-badge); -webkit-backdrop-filter: blur(var(--round-blur)); backdrop-filter: blur(var(--round-blur));
  }
  @media (hover: hover) {
    .tile:hover .go { opacity: 1; transform: none; }
    .tile .go:active { transform: scale(var(--play-press-scale)); }
    a.detail:hover { color: var(--text); }
  }
  @media (max-width: 760px) {
    .go { display: none; }
    a.detail { pointer-events: none; }
  }
</style>

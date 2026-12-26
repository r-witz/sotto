<script lang="ts">
// A tile with its name on the lower part of its cover: pins, genres, decades.
import type { Id } from 'sotto';
import { covers } from '$/backend/covers.svelte';
import { layout } from '$/app/layout.svelte';
import Icon from './Icon.svelte';
import { veil } from './veil';

interface Props {
  /** One, or four for a playlist. */
  pictures: readonly Id[];
  title: string;
  detail?: string;
  /** All of it for a screen reader. */
  spoken?: string;
  /** Without one it is not a link: while Home is edited. */
  href?: string;
  /** In px. */
  width: number;
  height?: number;
  /** The liked tracks have a heart instead of a cover. */
  liked?: boolean;
  onmenu?(event: MouseEvent): void;
}
let { pictures, title, detail, spoken = detail ? title + ', ' + detail : title, href, width, height = width, liked = false, onmenu }: Props = $props();
let none = $state.raw(false);
/** Before that the name stands on the ground of the tile, which is pale in the light theme. */
let drawn = $state.raw(false);

function draw(canvas: HTMLCanvasElement) {
  const shown = pictures.length < 4 ? pictures.slice(0, 1) : pictures.slice(0, 4), gone = new AbortController(), wide = width, high = height;
  const side = Math.ceil(Math.max(width, height) / (shown.length < 4 ? 1 : 2) * layout.density);
  const words = canvas.nextElementSibling as HTMLElement;
  void [covers.version, title, detail];
  const paint = (found: (ImageBitmap | null | undefined)[]) => {
    const there = found.filter((picture) => picture !== null && picture !== undefined);
    none = !liked && !there.length;
    const texts = Array.from(words.children as HTMLCollectionOf<HTMLElement>, ({ offsetTop, offsetHeight }) => ({ top: (words.offsetTop + offsetTop) / high, bottom: (words.offsetTop + offsetTop + offsetHeight) / high }));
    veil(canvas, there, wide, high, texts);
    drawn = true;
  };
  if (shown.every((id) => id && covers.has(id, side))) paint(shown.map((id) => covers.now(id, side)));
  else Promise.all(shown.map((id) => (id ? covers.load(id, side, gone.signal) : null))).then((found) => { if (!gone.signal.aborted) paint(found); }, () => {});
  return () => gone.abort();
}
</script>

<a
  {href} class={['veiled', { liked, drawn, large: detail }]} aria-label={spoken} role={href ? undefined : 'img'} style:height="{height}px"
  oncontextmenu={onmenu && ((event: MouseEvent) => { event.preventDefault(); onmenu(event); })}
>
  {#if liked}<Icon name="heart-fill" size={width * 0.42} />{:else if none}<Icon name="album" size={width * 0.34} />{/if}
  <canvas {@attach draw}></canvas>
  <span class="words"><b>{title}</b>{#if detail}<small class="cut">{detail}</small>{/if}</span>
</a>

<style>
  .veiled {
    position: relative; display: grid; place-items: center; overflow: hidden; border-radius: var(--pin-radius); background: var(--fill); color: var(--text3); box-shadow: var(--shadow-cover);
    transition: transform var(--time-hover) var(--curve-standard);
  }
  .large { border-radius: var(--wide-tile-radius); }
  .liked { background: var(--a); color: var(--ona); }
  .veiled::after { content: ""; position: absolute; inset: 0; border-radius: inherit; box-shadow: inset 0 0 0 1px var(--tile-edge); }
  canvas { position: absolute; inset: 0; width: 100%; height: 100%; }
  .words { position: absolute; left: 14px; right: 14px; bottom: 12px; color: var(--text); }
  .drawn .words { color: var(--tile-text); }
  b { display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; line-clamp: 2; overflow: hidden; font: var(--type-tile-title); letter-spacing: var(--tracking-tile-title); }
  .large b { font: var(--type-wide-tile-title); letter-spacing: var(--tracking-wide-tile-title); }
  small { display: block; font: var(--type-tile-detail); color: var(--text2); }
  .drawn small { color: var(--tile-text2); }
  [href]:active { transform: scale(var(--tile-press-scale)); }
  a:focus-visible { border-radius: var(--pin-radius); }
  @media (hover: hover) { [href]:hover { transform: scale(var(--tile-hover-scale)); } [href]:active { transform: scale(var(--tile-press-scale)); } }
  @media (max-width: 760px) { .words { left: 10px; right: 8px; bottom: 9px; } .large .words { left: 14px; bottom: 12px; } }
</style>

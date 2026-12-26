<script lang="ts">
// The cover of something, at the size it is drawn. While its picture is on the way, a smaller or larger one of the same cover stands in.
import type { Id } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { scroller } from '$/app/scroller.svelte';
import { covers } from '$/backend/covers.svelte';
import { coverFadeTime } from '$/shared/tokens';
import Icon from './Icon.svelte';

interface Props {
  cover: Id;
  /** The side in CSS pixels. */
  size: number;
  /** Artists are round. */
  round?: boolean;
}
let { cover, size, round = false }: Props = $props();

const side = $derived(Math.max(1, Math.ceil(size * layout.density - 0.01)));
/** Within this many ms a cover is there before its row has scrolled into view, and a fade would only be work that nobody sees. */
const QUICK = 60;
/** There is no picture. */
let none = $state.raw(false);

function draw(canvas: HTMLCanvasElement) {
  const id = cover, pixels = side;
  void covers.version;
  if (canvas.width !== pixels) canvas.width = canvas.height = pixels;
  const context = canvas.getContext('2d')!, paint = (picture: ImageBitmap) => context.drawImage(picture, 0, 0, pixels, pixels);
  const now = id ? covers.now(id, pixels) : undefined;
  if (now) paint(now); else context.clearRect(0, 0, pixels, pixels);
  none = !id;
  if (!id || covers.has(id, pixels) || scroller.hurried) return;
  const gone = new AbortController(), asked = performance.now();
  covers.load(id, pixels, gone.signal).then(
    (picture) => {
      if (gone.signal.aborted) return;
      if (!picture) { none = !now; return; }
      paint(picture);
      if (!now && performance.now() - asked > QUICK) canvas.animate([{ opacity: 0 }, { opacity: 1 }], coverFadeTime);
    },
    () => {}, // scrolled away
  );
  return () => gone.abort();
}
</script>

<span class={['cover', { round }]} data-cover>
  <canvas {@attach draw} aria-hidden="true"></canvas>
  {#if none}<span class="none"><Icon name={round ? 'artist' : 'music'} size={Math.round(size * (size < 200 ? 0.46 : 0.34))} /></span>{/if}
</span>

<style>
  .cover { position: relative; display: block; width: 100%; height: 100%; overflow: hidden; border-radius: inherit; background: var(--fill); }
  .round { border-radius: 50%; }
  canvas { width: 100%; height: 100%; }
  .none { position: absolute; inset: 0; display: grid; place-items: center; color: var(--text); mask: linear-gradient(var(--text3) 0 0); } /* text3 as a mask: the strokes of the note overlap, and would show it */
</style>

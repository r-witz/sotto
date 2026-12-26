<script lang="ts">
// The cover behind the page: blurred, fading out downwards, with grain. All of that is drawn into one picture when the cover, the theme or the size
// changes, so that scrolling and playing cost nothing here. Only the change from one picture to the next moves.
import type { Id, Look } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { theme } from '$/app/theme.svelte';
import { backdropTime } from '$/shared/tokens';
import { looks } from '$/backend/looks.svelte';
import { bake } from './bake';

let { cover, strong }: { cover: Id; /** The page is about this cover. Otherwise its light is weaker. */ strong: boolean } = $props();

let width = $state.raw(innerWidth), height = $state.raw(innerHeight);
let timer = 0;
// While the window is being resized the picture is stretched, and drawn again at the end.
const resized = () => { clearTimeout(timer); timer = window.setTimeout(() => { width = innerWidth; height = innerHeight; }, 150); };

let front: HTMLCanvasElement, back: HTMLCanvasElement;
let last = '';

$effect(() => {
  const { light } = theme, { phone } = layout, id = cover, kind = strong;
  void looks.version;
  const size = [width, height] as const;
  let gone = false;
  const draw = (look: Look | null) => {
    if (gone || !look) return;
    const what = [id, light, kind].join(), fade = last !== '' && what !== last;
    last = what;
    // The new picture lies on top and comes in over the old one.
    [front, back] = [back, front];
    bake(front, look, { width: size[0], height: size[1], light, phone, strong: kind });
    front.style.zIndex = '1';
    back.style.zIndex = '0';
    if (fade) front.animate([{ opacity: 0 }, { opacity: 1 }], { duration: layout.reducedMotion ? 0 : backdropTime, easing: 'ease' }).finished.then(rest, () => {}); else rest();
  };
  /** The picture below is no longer seen and gives its memory back. */
  const rest = () => { if (!gone) back.width = back.height = 0; };
  const now = looks.now(id, light);
  if (now) draw(now); else void looks.load(id, light).then(draw, () => {});
  return () => { gone = true; };
});
</script>

<svelte:window onresize={resized} />
<div class="backdrop" aria-hidden="true"><canvas bind:this={front}></canvas><canvas bind:this={back}></canvas></div>

<style>
  .backdrop { position: fixed; inset: 0; z-index: 0; background: var(--page); pointer-events: none; overflow: hidden; isolation: isolate; }
  canvas { position: absolute; inset: 0; width: 100%; height: 100%; }
</style>

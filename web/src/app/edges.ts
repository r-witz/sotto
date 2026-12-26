// Something is being dragged. Near the top or the bottom of the list, the list scrolls.
import type { Scroller } from './scroller.svelte';

/** How near, in px, to what is covered there anyway. */
const NEAR = 50;
/** In px per second. */
const SPEED = 500;

/** `y`: where the pointer is, from the top of what scrolls. `place` runs after each step. Returns how to stop. */
export function scrollAtEdges(scroller: Scroller, y: () => number, place: () => void): () => void {
  const [above, below] = scroller.covered();
  let last = performance.now(), frame = requestAnimationFrame(function step(now) {
    const by = y() < above + NEAR ? -1 : y() > scroller.height - below - NEAR ? 1 : 0;
    if (by) { scroller.to(scroller.top + by * SPEED * Math.min(now - last, 50) / 1000); place(); }
    last = now;
    frame = requestAnimationFrame(step);
  });
  return () => cancelAnimationFrame(frame);
}

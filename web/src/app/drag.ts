// Follows a pointer from its press until it is lifted.

/** Moving less than this many px is still a press. */
const SLOP = 6;

/** `end` runs only if something was moved. cancelled: the browser took the pointer away, for example to scroll. */
export function follow(event: PointerEvent, move: (now: PointerEvent, first: boolean) => void, end: (cancelled: boolean) => void): void {
  const { clientX, clientY, pointerId } = event, stop = new AbortController(), { signal } = stop;
  let moving = false;
  const done = (now: PointerEvent) => {
    if (now.pointerId !== pointerId) return;
    stop.abort();
    if (moving) end(now.type === 'pointercancel');
  };
  addEventListener('pointermove', (now) => {
    if (now.pointerId !== pointerId || (!moving && Math.hypot(now.clientX - clientX, now.clientY - clientY) < SLOP)) return;
    const first = !moving;
    moving = true;
    move(now, first);
  }, { signal });
  addEventListener('pointerup', done, { signal });
  addEventListener('pointercancel', done, { signal });
}

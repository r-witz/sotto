/** Whether something has to be drawn: while it is open, and a little longer, so that it can be seen leaving. */
export function lasting(open: () => boolean, time: number): () => boolean {
  let still = $state.raw(false);
  $effect(() => {
    if (open()) { still = true; return; }
    const timer = setTimeout(() => { still = false; }, time);
    return () => clearTimeout(timer);
  });
  return () => open() || still;
}

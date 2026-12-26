// The keys that move in a list or a grid.

/** Where a key leads from the place `at`. undefined: it is not one of these keys. `page`: how many rows fit on the screen. */
export function target(event: KeyboardEvent, at: number, count: number, page: number, columns = 1): number | undefined {
  if (event.ctrlKey || event.metaKey || event.altKey) return;
  const to = {
    ArrowUp: at - columns, ArrowDown: at + columns, Home: 0, End: count - 1, PageUp: Math.max(0, at - page * columns), PageDown: Math.min(count - 1, at + page * columns),
    ...(columns > 1 && { ArrowLeft: at - 1, ArrowRight: at + 1 }),
  }[event.key];
  if (to === undefined) return;
  event.preventDefault();
  event.stopPropagation();
  return to < 0 || to >= count ? at : to;
}

// The arrow keys in a group of choices that is one stop for the Tab key.

/** Moves the focus to the next or previous choice. Returns which one that is, or -1 for any other key. */
export function arrows(event: KeyboardEvent): number {
  const by = event.key === 'ArrowRight' || event.key === 'ArrowDown' ? 1 : event.key === 'ArrowLeft' || event.key === 'ArrowUp' ? -1 : 0;
  if (!by) return -1;
  event.preventDefault();
  event.stopPropagation();
  const all = [...(event.currentTarget as Element).querySelectorAll<HTMLElement>('[role="radio"]')];
  const next = (all.indexOf(document.activeElement as HTMLElement) + by + all.length) % all.length;
  all[next]?.focus();
  return next;
}

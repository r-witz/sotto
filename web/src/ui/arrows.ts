// The arrow keys in a group of choices that is one stop for the Tab key.

/** Moves the focus to the next or previous choice, and returns that. Nothing for any other key. */
export function move(event: KeyboardEvent): HTMLElement | undefined {
  const by = event.key === 'ArrowRight' || event.key === 'ArrowDown' ? 1 : event.key === 'ArrowLeft' || event.key === 'ArrowUp' ? -1 : 0;
  if (!by) return;
  event.preventDefault();
  event.stopPropagation();
  const all = [...(event.currentTarget as Element).querySelectorAll<HTMLElement>('[role="radio"]')];
  const next = all.at((all.indexOf(document.activeElement as HTMLElement) + by) % all.length);
  next?.focus();
  return next;
}
/** The same, and chooses it. */
export const choose = (event: KeyboardEvent): void => move(event)?.click();

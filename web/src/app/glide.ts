// Things that change places in a list go there instead of jumping.
import { flushSync } from 'svelte';
import { reorderTime } from '$/shared/tokens';
import { layout } from './layout.svelte';
import { token } from './token';

/** Goes from `transform` to its own place. */
export function arrive(element: Element, transform: string): void {
  if (!layout.reducedMotion) element.animate([{ transform }, { transform: 'none' }], { duration: reorderTime, easing: token('--curve-reorder') });
}

/** Runs `change` and lets the children of `parent` go to their new places. `except`: the one that the pointer holds. */
export function glide(parent: Element, change: () => void, except?: Element): void {
  const before = Array.from(parent.children, (child) => [child, child.getBoundingClientRect()] as const);
  flushSync(change);
  for (const [child, old] of before) {
    if (child === except || !child.isConnected) continue;
    const now = child.getBoundingClientRect(), x = old.left - now.left, y = old.top - now.top;
    if (x || y) arrive(child, `translate(${x}px, ${y}px)`);
  }
}

/** Lets go of something that was carried: it goes from where the pointer left it to its place. */
export function settle(element: HTMLElement): void {
  const { transform } = element.style;
  element.style.transform = '';
  if (transform) arrive(element, transform);
}

/** The same list with one item at another place. */
export function moved<T>(items: readonly T[], from: number, to: number): T[] {
  const rest = items.toSpliced(from, 1);
  return rest.toSpliced(to, 0, items[from]!);
}

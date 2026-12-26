// The cover that was pressed becomes the cover of the page. A tile marks its cover with data-cover, a page its large one with data-hero.
import { layout } from './layout.svelte';

const NAME = 'cover';

export async function morph(from: Element | undefined, change: () => void): Promise<void> {
  const small = from?.closest('[data-tile]')?.querySelector<HTMLElement>('[data-cover]');
  if (!small || layout.reducedMotion || !document.startViewTransition) return change();
  small.style.viewTransitionName = NAME;
  let large: HTMLElement | null = null;
  const transition = document.startViewTransition(() => {
    small.style.viewTransitionName = '';
    change();
    large = document.querySelector<HTMLElement>('[data-hero]');
    if (large) large.style.viewTransitionName = NAME;
  });
  void transition.finished.finally(() => { if (large) large.style.viewTransitionName = ''; });
  await transition.updateCallbackDone;
}

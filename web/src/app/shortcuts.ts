// The keys that work everywhere.
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { view } from '$/player/view.svelte';
import { overlay, undo } from '$/ui/overlay.svelte';
import { router } from './router.svelte';
import { search } from './search.svelte';

const TEN = 10000;

export function shortcuts(event: KeyboardEvent): void {
  if (library.status !== 'ready' || overlay.menu || overlay.dialog || event.defaultPrevented) return;
  const target = event.target as HTMLElement, typing = target.matches('input, textarea');
  if (((event.ctrlKey || event.metaKey) && event.key === 'k') || (event.key === '/' && !typing)) {
    event.preventDefault();
    return search.open();
  }
  if ((event.ctrlKey || event.metaKey) && event.key === 'z' && !typing) {
    event.preventDefault();
    return undo();
  }
  if (event.ctrlKey || event.metaKey || event.altKey) return;
  if (typing) { if (event.key === 'Escape') target.blur(); return; }
  const keys: Record<string, () => void> = {
    ' ': () => player.toggle(), n: () => player.next(), p: () => player.previous(), ArrowLeft: () => player.skip(-TEN), ArrowRight: () => player.skip(TEN),
    q: () => view.toggle('queue'), l: () => view.toggle('lyrics'), f: () => (view.large ? view.close() : view.open()), ...(search.here && { Escape: () => router.back() }), ...(view.large && { Escape: () => view.close() }),
  };
  const run = keys[event.key.length === 1 ? event.key.toLowerCase() : event.key];
  // On a button the space bar presses that button.
  if (!run || (event.key === ' ' && target.matches('button, [role="switch"], [role="slider"]'))) return;
  event.preventDefault();
  run();
}

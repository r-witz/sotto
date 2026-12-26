// Gives a part of the app the colours that the backend chose for a cover.
import type { Id, Look } from 'sotto';
import { theme } from '$/app/theme.svelte';
import { looks } from '$/backend/looks.svelte';

const colour = (value: number) => '#' + value.toString(16).padStart(6, '0');

/** For an effect: it has to run again when the theme or the pictures change. */
export function paint({ style }: HTMLElement, cover: Id): (() => void) | undefined {
  const { light } = theme;
  void looks.version;
  if (!cover) return;
  let gone = false;
  const apply = (look: Look | null) => {
    if (gone || !look) return;
    for (const [name, value] of [['--a', look.fill], ['--at', look.line], ['--tt', look.text], ['--ona', look.onFill]] as const) style.setProperty(name, colour(value));
  };
  const now = looks.now(cover, light);
  if (now) apply(now); else void looks.load(cover, light).then(apply);
  return () => { gone = true; };
}

// Which address shows which page.
import album from '$/pages/album';
import albums from '$/pages/albums';
import playlist from '$/pages/playlist';
import type { Page } from './page';

const routes: [path: RegExp, page: Page<any>][] = [
  [/^\/albums$/, albums],
  [/^\/album\/(\d+)$/, album],
  [/^\/playlist\/(\d+)$/, playlist],
];

/** An address that does not exist leads to the albums. */
export function find(path: string): { page: Page<any>; id: number } {
  for (const [form, page] of routes) {
    const match = form.exec(path);
    if (match) return { page, id: Number(match[1] ?? 0) };
  }
  return { page: albums as Page<any>, id: 0 };
}

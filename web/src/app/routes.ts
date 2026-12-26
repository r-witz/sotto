// Which address shows which page.
import album from '$/pages/album';
import artist from '$/pages/artist';
import { albums, artists, playlists } from '$/pages/overview';
import playlist from '$/pages/playlist';
import { sources } from '$/sources/part';
import type { Page } from './page';

/** A page, or how to get it when it is in a part of the app that is loaded on demand. */
type Entry = Page<any> | (() => Promise<Page<any>>);

const routes: [path: RegExp, page: Entry][] = [
  [/^\/albums$/, albums],
  [/^\/artists$/, artists],
  [/^\/playlists$/, playlists],
  [/^\/album\/(\d+)$/, album],
  [/^\/artist\/(\d+)$/, artist],
  [/^\/playlist\/(\d+)$/, playlist],
  [/^\/settings$/, () => sources.load().then(({ settings }) => settings)],
];

/** An address that does not exist leads to the albums. */
export function find(path: string): { page: Entry; id: number } {
  for (const [form, page] of routes) {
    const match = form.exec(path);
    if (match) return { page, id: Number(match[1] ?? 0) };
  }
  return { page: albums, id: 0 };
}

// Which address shows which page.
import { more } from './more.svelte';
import album from '$/pages/album';
import home from '$/pages/home/page';
import { albums, artists, playlists } from '$/pages/overview';
import type { Page } from './page';

/** A page, or how to get it when it is in a part of the app that is loaded on demand. */
type Entry = Page<any> | (() => Promise<Page<any>>);

const routes: [path: RegExp, page: Entry][] = [
  [/^\/$/, home],
  [/^\/home\/edit$/, () => more.load().then((all) => all.edit)],
  [/^\/albums$/, albums],
  [/^\/artists$/, artists],
  [/^\/playlists$/, playlists],
  [/^\/album\/(\d+)$/, album],
  [/^\/artist\/(\d+)$/, () => more.load().then(({ artist }) => artist)],
  [/^\/playlist\/(\d+)$/, () => more.load().then(({ playlist }) => playlist)],
  [/^\/search$/, () => more.load().then(({ search }) => search)],
  [/^\/genre\/(\d+)$/, () => more.load().then(({ genre }) => genre)],
  [/^\/decade\/(\d+)$/, () => more.load().then(({ decade }) => decade)],
  [/^\/settings$/, () => more.load().then(({ settings }) => settings)],
];

/** An address that does not exist leads to Home. */
export function find(path: string): { page: Entry; id: number } {
  for (const [form, page] of routes) {
    const match = form.exec(path);
    if (match) return { page, id: Number(match[1] ?? 0) };
  }
  return { page: home, id: 0 };
}

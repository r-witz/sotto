// Goes from page to page with the History API. A page is loaded first and then shown, and going back finds it where it was.
import { flushSync } from 'svelte';
import type { Id } from 'sotto';
import { library } from '$/backend/library.svelte';
import type { Page } from './page';
import { looks } from '$/backend/looks.svelte';
import { appName, problemNoConnection } from '$/shared/texts';
import { say } from '$/ui/overlay.svelte';
import { morph } from './morph';
import { find } from './routes';
import { scroller } from './scroller.svelte';
import { theme } from './theme.svelte';

interface Shown {
  /** Of this place in the history. */
  key: string;
  path: string;
  page: Page<any>;
  id: number;
  data: unknown;
}

const PLACES = 'sotto.places';
/** How long a page waits for the colours of its cover, in ms. After that it is shown in the old ones. */
const PATIENCE = 120;
const BASE = import.meta.env.BASE_URL.replace(/\/$/, '');
/** The open player lies over the page. It has an address of its own, so that Back closes it. */
const PLAYER = '/now';
/** The page that an address of this app means. */
export const pathOf = ({ pathname }: { pathname: string }): string => decodeURI(pathname).slice(BASE.length) || '/';
const address = () => pathOf(location);
/** The address of the page, also while the player covers it. */
const pathNow = (): string => (address() === PLAYER ? (history.state?.page ?? '/') : address());
const newKey = () => Math.random().toString(36).slice(2);

class Router {
  shown = $state.raw<Shown | null>(null);
  /** The player covers the page. */
  playerOpen = $state.raw(false);

  /** How far each place in the history was scrolled. */
  readonly #tops = new Map<string, number>(JSON.parse(sessionStorage.getItem(PLACES) ?? '[]'));
  /** Counts the ways that were begun, because only the last one counts. */
  #ways = 0;
  /** Counts how often a page was read again, and which of these is shown: an older one never takes the place of a newer one. */
  #reads = 0;
  #read = 0;
  #stop = () => {};

  start(): void {
    history.scrollRestoration = 'manual';
    addEventListener('popstate', () => {
      const key = history.state?.key;
      this.playerOpen = address() === PLAYER;
      if (key && key === this.shown?.key) this.#ways++; // only the player came or went, and a page still on its way is no longer wanted
      else void this.#show(this.#tops.get(key) ?? 0);
    });
    addEventListener('pagehide', () => { this.#remember(); sessionStorage.setItem(PLACES, JSON.stringify([...this.#tops].slice(-50))); });
    document.addEventListener('click', (event) => this.#follow(event));
    if (!history.state?.key) history.replaceState({ key: newKey() }, '');
    this.playerOpen = address() === PLAYER;
    void this.#show(this.#tops.get(history.state.key) ?? 0);
  }

  /** from: what was pressed. A cover in it becomes the cover of the page. */
  go(path: string, { replace = false, from }: { replace?: boolean; from?: Element } = {}): void {
    if (path === pathNow()) return this.playerOpen ? this.closePlayer() : scroller.to(0);
    this.#remember();
    replace ||= this.playerOpen;
    this.playerOpen = false;
    history[replace ? 'replaceState' : 'pushState']({ key: newKey(), inside: !replace || history.state?.inside }, '', BASE + path);
    void this.#show(0, from);
  }

  /** Back, but never out of the app. */
  back(): void { if (history.state?.inside) history.back(); else this.go('/', { replace: true }); }

  openPlayer(): void {
    if (this.playerOpen) return;
    history.pushState({ ...history.state, inside: true, page: pathNow() }, '', BASE + PLAYER);
    this.playerOpen = true;
  }
  closePlayer(): void {
    if (!this.playerOpen) return;
    this.playerOpen = false;
    if (history.state.inside) history.back(); else history.replaceState(history.state, '', BASE + pathNow());
  }

  #remember(): void { if (this.shown) this.#tops.set(this.shown.key, scroller.read()); }

  async #show(top: number, from?: Element): Promise<void> {
    this.#remember();
    const way = ++this.#ways, path = pathNow(), { key } = history.state, { page: entry, id } = find(path);
    const page = typeof entry === 'function' ? await entry().catch(() => null) : entry;
    if (way !== this.#ways) return;
    if (!page) return this.#stay();
    const data = await page.load(id).catch((error: unknown) => { console.error(error); return null; });
    if (way !== this.#ways) return;
    if (data === null) { // the album is gone, or the address was never right
      history.replaceState({ ...history.state }, '', BASE + '/albums');
      return path === '/albums' ? undefined : this.#show(0);
    }
    const cover = page.cover?.(data);
    if (cover) await Promise.race([looks.load(cover, theme.light).catch(() => {}), new Promise((done) => setTimeout(done, PATIENCE))]);
    if (way !== this.#ways) return;
    await morph(from, () => {
      this.#stop();
      flushSync(() => { this.shown = { key, path, page, id, data }; });
      scroller.to(top);
      flushSync();
    });
    if (!from?.matches(':focus-visible')) scroller.focus();
    this.#stop = library.onChange(page.refresh, () => this.reload());
  }

  /** A page that is not on this device cannot be fetched now. */
  #stay(): void {
    say(problemNoConnection);
    if (!this.shown) return this.go('/albums', { replace: true });
    history.replaceState({ ...history.state, key: this.shown.key }, '', BASE + this.shown.path);
  }

  /** Reads the page again, where it stands. */
  async reload(): Promise<void> {
    const { shown } = this;
    if (!shown) return;
    const read = ++this.#reads, data = await shown.page.load(shown.id, shown.data);
    if (this.shown?.key !== shown.key || read < this.#read) return;
    this.#read = read;
    if (data === null) return this.go('/albums', { replace: true });
    this.shown = { ...shown, data };
  }

  /** Links are ordinary links. A plain click stays in the page. */
  #follow(event: MouseEvent): void {
    if (event.defaultPrevented || event.button || event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    const link = (event.target as Element).closest('a');
    if (!link || link.origin !== location.origin || link.target || link.hasAttribute('download')) return;
    event.preventDefault();
    this.go(pathOf(link), { from: link, replace: link.dataset.replace !== undefined });
  }

  get title(): string { return this.shown?.page.title(this.shown.data) ?? appName; }
  get cover(): Id { return this.shown?.page.cover?.(this.shown.data) ?? 0; }
}

export const router = new Router();
export const href = (path: string): string => BASE + path;

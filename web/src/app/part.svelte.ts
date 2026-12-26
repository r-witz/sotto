// Parts of the app that are not in its first file. They are fetched once the app has nothing else to do, so that they are there before anybody asks for them.
const AGAIN = 'sotto.again';
/** The app starts again at most this often because of a missing file, in ms. */
const PAUSE = 60_000;
/** After this time the first picture stands and the other parts may come, in ms. */
const START = 1500;

const parts: (() => Promise<unknown>)[] = [];

export class Part<T> {
  /** What is in it, once it is there. */
  now = $state.raw<T | null>(null);
  readonly #import: () => Promise<T>;

  constructor(load: () => Promise<T>) {
    this.#import = load;
    parts.push(async () => { this.now ??= await load(); });
  }

  /** Rejects if it cannot be had. */
  async load(): Promise<T> {
    try { return (this.now ??= await this.#import()); } catch (error) {
      // After a release the files of the version that runs here may be gone. The new one is there after a reload.
      const last = Number(sessionStorage.getItem(AGAIN));
      if (Date.now() - last < PAUSE || !(await fetch(import.meta.env.BASE_URL, { cache: 'no-store' }).catch(() => null))?.ok) throw error;
      sessionStorage.setItem(AGAIN, String(Date.now()));
      location.reload();
      return new Promise(() => {});
    }
  }
}

/** Fetches all parts, one after the other. What fails is tried again when it is needed. */
export function fetchParts(): void {
  setTimeout(async () => { for (const fetchPart of parts) await fetchPart().catch(() => {}); }, START);
}

// The part of the app that is not in its first file: src/more.ts. It is fetched once the app has nothing else to do, so that it is there before anybody asks for it.
const AGAIN = 'sotto.again';
/** The app starts again at most this often because of a missing file, in ms. */
const PAUSE = 60_000;
/** After this time the first picture stands and the rest may come, in ms. */
const START = 1500;

type Parts = typeof import('../more');

class More {
  /** What is in it, once it is there. */
  now = $state.raw<Parts | null>(null);

  /** Fetches it soon. If that fails, it is tried again when it is needed. */
  fetch(): void { setTimeout(async () => { this.now ??= await import('../more').catch(() => null); }, START); }

  /** Rejects if it cannot be had. */
  async load(): Promise<Parts> {
    try { return (this.now ??= await import('../more')); } catch (error) {
      // After a release the files of the version that runs here may be gone. The new one is there after a reload.
      const last = Number(sessionStorage.getItem(AGAIN));
      if (Date.now() - last < PAUSE || !(await fetch(import.meta.env.BASE_URL, { cache: 'no-store' }).catch(() => null))?.ok) throw error;
      sessionStorage.setItem(AGAIN, String(Date.now()));
      location.reload();
      return new Promise(() => {});
    }
  }
}

export const more = new More();

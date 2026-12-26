// The library of the backend: opens it, and tells what state it is in. Everything else in the app goes through here.
import { Kind, Problem, Sotto, Source, SottoError, showPlaying, type Events, type FolderState, type ScanState, type SignInState, type SourceState } from 'sotto';

export type Status =
  | 'opening'
  | 'ready'
  /** Another tab has it. */
  | 'in-use'
  /** The browser gives this page no storage. */
  | 'no-storage'
  /** It could not be opened, or it stopped after an error. What was saved is safe. */
  | 'broken';

type Listener = { types: ReadonlySet<keyof Events>; run: () => void };

/** Changes that arrive within this time count as one. During a scan there are many. */
const TOGETHER = 60;
/** So often the server is asked for what is new while somebody looks, and while it does not answer, in ms. */
const NEWS = 300_000, AGAIN = 15_000;
/** The first scan has the page for itself until there are so many albums. */
const ENOUGH = 12;

class Library {
  status = $state.raw<Status>('opening');
  source = $state.raw<SourceState>()!;
  scan = $state.raw<ScanState>()!;
  signIn = $state.raw<SignInState>()!;
  folders = $state.raw<readonly FolderState[]>([]);
  /** The browser has promised not to delete the library when the disk is nearly full. */
  persisted = $state.raw(false);
  /** Music is being read for the first time, and there is next to nothing yet. */
  firstScan = $state.raw(false);
  /** The browser plays no sound before a click or a key. */
  blocked = $state.raw(false);

  #api: Sotto | undefined;
  /** Takes the music out of the media panel of the system. */
  #hidePlaying = () => {};
  /** Asks the server for what is new, and so whether it is there. */
  ask = () => {};
  readonly #listeners = new Set<Listener>();
  readonly #early: (() => void)[] = [];
  /** Opens the library if the other tab gives no answer. */
  #waiting = 0;
  /** How tabs ask each other for the library. */
  readonly #tabs = new BroadcastChannel('sotto');

  constructor() {
    this.#tabs.onmessage = async ({ data }) => {
      if (data === 'give' && this.status === 'ready') {
        this.status = 'in-use';
        this.#hidePlaying();
        await this.#api?.close();
        this.#tabs.postMessage('given');
      } else if (data === 'given' && this.status === 'opening') this.#openHere();
    };
  }

  /** The server has not answered for a while. What is on this device still plays. */
  get offline(): boolean { return this.source.type > Source.LOCAL && !this.source.connected; }

  /** The backend's own interface. Only for what runs after the library has opened. */
  get api(): Sotto {
    if (!this.#api) throw new Error('The library is not open');
    return this.#api;
  }

  async open(): Promise<void> {
    this.status = 'opening';
    try {
      const api = await Sotto.open();
      this.#api = api;
      this.#follow(api);
      this.#hidePlaying = showPlaying(api);
      await sourceKnown(api);
      this.source = api.source;
      for (const run of this.#early.splice(0)) run();
      this.status = 'ready';
      this.ask();
    } catch (error) {
      const problem = error instanceof SottoError ? error.problem : undefined;
      this.status = problem === Problem.IN_USE ? 'in-use' : problem === Problem.NOT_ALLOWED ? 'no-storage' : 'broken';
      if (this.status === 'broken') console.error(error);
    }
  }

  /** Takes the library over from the tab that has it. */
  takeOver(): void {
    this.status = 'opening';
    this.#tabs.postMessage('give');
    // A tab that was closed or has crashed gives no answer.
    this.#waiting = window.setTimeout(() => this.#openHere(), 1500);
  }

  #openHere(): void {
    clearTimeout(this.#waiting);
    // This tab had it before, and everything on the screen still belongs to the library that was closed then.
    if (this.#api) location.reload(); else void this.open();
  }

  /** Runs once the library is open: at once if it is already. */
  onOpen(run: () => void): void {
    if (this.#api) run(); else this.#early.push(run);
  }

  /** Runs shortly after any of these events, once for several together. Returns a function that ends it. */
  onChange(types: Iterable<keyof Events>, run: () => void): () => void {
    let timer = 0;
    const listener: Listener = { types: new Set(types), run: () => { timer ||= window.setTimeout(() => { timer = 0; run(); }, TOGETHER); } };
    this.#listeners.add(listener);
    return () => { clearTimeout(timer); this.#listeners.delete(listener); };
  }

  #follow(api: Sotto): void {
    const read = () => { this.source = api.source; this.scan = api.scanState; this.signIn = api.signInState; };
    read();
    for (const type of ['source', 'sign_in'] as const) api.on(type, read);
    api.on('scan', async () => {
      this.scan = api.scanState;
      const { type } = this.source;
      if (this.scan.running || type <= Source.LOCAL) return;
      // Only this call says whether the server answered. A sync gives up after about 5 s, so there is no need to wait any longer.
      const now = await api.known(type);
      if (now && api.source.type === type) this.source = { ...api.source, connected: now.connected };
    });
    // Local folders are read by themselves when they are opened. A server has to be asked.
    let asked = 0;
    const ask = (after: number) => {
      if (this.status !== 'ready' || this.source.type <= Source.LOCAL || this.scan.running || document.hidden || Date.now() - asked < after) return;
      asked = Date.now();
      void api.scan(false);
    };
    addEventListener('online', () => ask(0));
    document.addEventListener('visibilitychange', () => ask(NEWS / 5));
    setInterval(() => ask(this.source.connected ? NEWS : AGAIN), AGAIN);
    this.ask = () => ask(0);
    let empty = false, before = false;
    const count = async () => {
      const { running } = this.scan, begins = running && !before;
      before = running;
      if (!running) this.firstScan = false;
      if (!begins && !this.firstScan) return;
      const { count: albums } = await api.list(Kind.ALBUM, { first: 0 });
      if (begins) empty = !albums;
      this.firstScan = this.scan.running && empty && albums < ENOUGH;
    };
    this.onChange(['source', 'scan', 'library'], () => void count());
    this.folders = [...api.folders];
    this.persisted = api.persisted;
    this.blocked = api.output === 'blocked';
    api.on('folders', (folders) => { this.folders = [...folders]; });
    api.on('persisted', (yes) => { this.persisted = yes; });
    api.on('output', (state) => { this.blocked = state === 'blocked'; });
    api.on('crash', (why) => { console.error(why); if (this.status === 'ready') this.status = 'broken'; });
    const all: (keyof Events)[] = ['source', 'library', 'scan', 'track', 'player', 'queue', 'likes', 'playlists', 'home', 'lyrics', 'downloads', 'covers'];
    for (const type of all) api.on(type, () => { for (const listener of this.#listeners) if (listener.types.has(type)) listener.run(); });
  }
}

/** Right after opening, the source of the last time is still being loaded. Its event comes soon, or never if none was chosen yet. */
function sourceKnown(api: Sotto): Promise<void> {
  if (api.source.type) return Promise.resolve();
  return new Promise((done) => {
    const end = () => { stop(); clearTimeout(timer); done(); };
    const stop = api.on('source', end), timer = setTimeout(end, 400);
  });
}

export const library = new Library();

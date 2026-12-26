// The player as the screen shows it. A press shows at once; the backend then says what really happened.
import { createSubscriber } from 'svelte/reactivity';
import { Kind, Repeat, type Id, type PlayerState, type Track } from 'sotto';
import { library } from './library.svelte';

/** How often the position moves on the screen, in ms. */
const STEP = 250;

class Player {
  state = $state.raw<PlayerState>()!;
  track = $state.raw<Track | null>(null);

  readonly #clock = createSubscriber((update) => {
    let timer = 0;
    // Wakes up only while the position moves and somebody can see it, in time with the seconds of the track.
    const tick = () => {
      clearTimeout(timer);
      update();
      const { playing, waiting } = library.api.player;
      if (!playing || waiting || library.api.output !== 'running' || document.hidden) return;
      timer = window.setTimeout(tick, STEP - (library.api.position() % STEP) + 2);
    };
    const { api } = library, gone = new AbortController();
    const stops = [api.on('player', tick), api.on('track', tick), api.on('output', tick), () => gone.abort()];
    document.addEventListener('visibilitychange', tick, { signal: gone.signal });
    tick();
    return () => { clearTimeout(timer); for (const stop of stops) stop(); };
  });

  constructor() {
    library.onOpen(() => {
      const { api } = library;
      const read = () => { this.state = { ...api.player }; if (this.state.track !== (this.track?.id ?? 0)) void this.#readTrack(); };
      read();
      api.on('player', read);
      api.on('track', read);
      library.onChange(['library', 'source', 'likes'], () => this.#readTrack());
    });
  }

  /** The position in ms. Whoever reads it in a component is drawn again as it moves. */
  get position(): number { this.#clock(); return library.api.position(); }
  /** Not while the browser holds the sound back until the first click: a press on the button then has to start it. */
  get playing(): boolean { return this.state.playing && !library.blocked; }
  /** As the slider shows it: 0 while the sound is off. */
  get volume(): number { return this.state.muted ? 0 : this.state.volume; }

  async #readTrack(): Promise<void> {
    const { track } = library.api.player;
    const [row] = track ? await library.api.rows(Kind.TRACK, Uint32Array.of(track)) : [];
    if (track === library.api.player.track) this.track = row?.id ? row : null;
  }

  #show(change: Partial<PlayerState>): void { this.state = { ...this.state, ...change }; }

  setPlaying(playing: boolean): void { this.#show({ playing }); void library.api.setPlaying(playing); }
  toggle(): void { this.setPlaying(!this.playing); }
  next(): void { void library.api.next(); }
  previous(): void { void library.api.previous(); }
  seek(position: number): void { void library.api.seek(position); }
  /** Moves by so many ms, but never on to the next track. */
  skip(by: number): void { this.seek(Math.min(library.api.position() + by, this.state.length - 1000)); }

  toggleShuffle(): void { const shuffle = !this.state.shuffle; this.#show({ shuffle }); void library.api.setShuffle(shuffle); }
  nextRepeat(): void {
    const repeat = this.state.repeat === Repeat.OFF ? Repeat.ALL : this.state.repeat === Repeat.ALL ? Repeat.ONE : Repeat.OFF;
    this.#show({ repeat });
    void library.api.setRepeat(repeat);
  }

  setVolume(volume: number): void {
    volume = Math.min(1, Math.max(0, volume));
    if (this.state.muted) void library.api.setMuted(false);
    this.#show({ volume, muted: false });
    void library.api.setVolume(volume);
  }
  toggleMuted(): void {
    if (!this.state.volume) return this.setVolume(0.6); // it was turned down all the way, so there is nothing to go back to
    const muted = !this.state.muted;
    this.#show({ muted });
    void library.api.setMuted(muted);
  }

  /** Plays all of something, from its track at `start`. */
  play(kind: Kind, id: Id, start = 0): void { void library.api.play(kind, id, start, false); }
  shuffle(kind: Kind, id: Id): void { void library.api.play(kind, id, 0xffffffff, true); }
  /** Whether the music was started from this album, artist or playlist. */
  isFrom(kind: Kind, id: Id): boolean { return this.state.from === id && this.state.fromKind === kind; }
}

export const player = new Player();

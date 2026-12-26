// The colours of a cover, and the blurred cover behind the page. The backend chooses them; nothing is computed here.
import type { Id, Look } from 'sotto';
import { library } from './library.svelte';

/** A look is 37 KB. This many are kept. */
const MOST = 24;

class Looks {
  /** Grows when pictures have changed. */
  version = $state.raw(0);
  readonly #kept = new Map<string, Look | null>();

  constructor() {
    library.onOpen(() => library.api.on('covers', () => { this.#kept.clear(); this.version++; }));
  }

  now(cover: Id, light: boolean): Look | null | undefined { return this.#kept.get(cover + (light ? '/light' : '/dark')); }

  /** null: the picture cannot be read. */
  async load(cover: Id, light: boolean): Promise<Look | null> {
    const kept = this.now(cover, light);
    if (kept !== undefined) return kept;
    const look = await library.api.look(cover, light);
    this.#kept.set(cover + (light ? '/light' : '/dark'), look);
    if (this.#kept.size > MOST) this.#kept.delete(this.#kept.keys().next().value!);
    return look;
  }
}

export const looks = new Looks();

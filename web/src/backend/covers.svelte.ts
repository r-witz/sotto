// Covers at the size they are drawn. Only those near the screen, and the ones seen last, are in memory.
import type { Id } from 'sotto';
import { library } from './library.svelte';

/** How many bytes of pictures are kept: about three screens full. */
const MOST = 48 << 20;

const key = (cover: Id, side: number) => cover + '/' + side;
const bytes = (picture: ImageBitmap) => picture.width * picture.height * 4;

class Covers {
  /** Grows when pictures have changed: whoever draws one then draws it again. */
  version = $state.raw(0);
  /** The one used last is at the end. */
  readonly #kept = new Map<string, ImageBitmap>();
  /** The sizes that are kept of each cover. */
  readonly #sides = new Map<Id, Set<number>>();
  #size = 0;

  constructor() {
    library.onOpen(() => {
      library.api.on('covers', ({ id }) => {
        for (const cover of id ? [id] : [...this.#sides.keys()]) for (const side of [...(this.#sides.get(cover) ?? [])]) this.#drop(cover, side);
        this.version++;
      });
    });
  }

  /** The picture at this size, or else at the size next to it: better than nothing until the right one is there. */
  now(cover: Id, side: number): ImageBitmap | undefined {
    const picture = this.#kept.get(key(cover, side));
    if (picture) { // it is now the one used last
      this.#kept.delete(key(cover, side));
      this.#kept.set(key(cover, side), picture);
      return picture;
    }
    const [nearest] = [...(this.#sides.get(cover) ?? [])].sort((a, b) => Math.abs(a - side) - Math.abs(b - side));
    return nearest === undefined ? undefined : this.#kept.get(key(cover, nearest));
  }

  has(cover: Id, side: number): boolean { return this.#kept.has(key(cover, side)); }

  /** Fetches the picture. null: there is none. */
  async load(cover: Id, side: number, signal?: AbortSignal): Promise<ImageBitmap | null> {
    const kept = this.#kept.get(key(cover, side));
    if (kept) return kept;
    const { version } = this, picture = await library.api.cover(cover, side, { signal });
    // Asked for twice at the same time, or changed in the meantime.
    const other = this.#kept.get(key(cover, side));
    if (other) { picture?.close(); return other; }
    if (picture && version === this.version && !signal?.aborted) this.#keep(cover, side, picture);
    return picture;
  }

  #keep(cover: Id, side: number, picture: ImageBitmap): void {
    this.#kept.set(key(cover, side), picture);
    if (!this.#sides.has(cover)) this.#sides.set(cover, new Set());
    this.#sides.get(cover)!.add(side);
    this.#size += bytes(picture);
    for (const oldest of this.#kept.keys()) {
      if (this.#size <= MOST) break;
      const [id, size] = oldest.split('/').map(Number) as [Id, number];
      this.#drop(id, size);
    }
  }

  #drop(cover: Id, side: number): void {
    const picture = this.#kept.get(key(cover, side));
    if (!picture) return;
    this.#size -= bytes(picture);
    picture.close();
    this.#kept.delete(key(cover, side));
    const sides = this.#sides.get(cover)!;
    sides.delete(side);
    if (!sides.size) this.#sides.delete(cover);
  }
}

export const covers = new Covers();

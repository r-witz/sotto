// The tracks after the one playing. They are read only while somebody looks at them. A change shows at once, before the backend has made it.
import { createSubscriber } from 'svelte/reactivity';
import { Kind, type Id, type Track } from 'sotto';
import { library } from '$/backend/library.svelte';
import { messageQueueCleared, messageRemovedFromQueue } from '$/shared/texts';
import { noteChange, sayChange } from '$/ui/overlay.svelte';

interface Next {
  tracks: Uint32Array;
  /** Which of them it is, because a track can be there twice. */
  entries: Uint32Array;
  /** All together, in ms. */
  length: number;
}
/** After so many rows the memory for them begins anew. */
const MOST = 2000;

function moved(list: Uint32Array, from: number, to: number): Uint32Array {
  const next = list.slice(), item = next[from]!;
  if (from < to) next.copyWithin(from, from + 1, to + 1); else next.copyWithin(to + 1, to, from);
  next[to] = item;
  return next;
}

class Queue {
  #next = $state.raw<Next | null>(null);
  /** Counts the rows that have arrived. */
  #arrived = $state.raw(0);
  #rows = new Map<Id, Track>();
  /** The rows on the screen. */
  #from = 0;
  #to = 0;
  #reads = 0;

  readonly #follow = createSubscriber(() => {
    void this.#read();
    const stops = [library.onChange(['queue', 'track'], () => this.#read()), library.onChange(['library', 'source'], () => { this.#rows.clear(); return this.#read(); })];
    return () => { for (const stop of stops) stop(); };
  });

  /** null: not known yet. */
  get next(): Next | null { this.#follow(); return this.#next; }

  async #read(): Promise<void> {
    const read = ++this.#reads, { current, tracks, entries } = await library.api.queue(), next = tracks.subarray(current + 1);
    if (this.#rows.size > MOST) this.#rows.clear();
    const [length] = await Promise.all([library.api.lengthOf(next), this.#fetch(next)]);
    if (read === this.#reads) this.#next = { tracks: next, entries: entries.subarray(current + 1), length };
  }

  async #fetch(tracks: Uint32Array): Promise<void> {
    const missing = tracks.slice(this.#from, this.#to).filter((id) => !this.#rows.has(id));
    if (!missing.length) return;
    for (const row of await library.api.rows(Kind.TRACK, missing)) if (row) this.#rows.set(row.id, row);
    this.#arrived++;
  }

  /** undefined for the moment until it has arrived. */
  row(index: number): Track | undefined {
    void this.#arrived;
    return this.#rows.get(this.next!.tracks[index]!);
  }
  async ahead(from: number, to: number): Promise<void> {
    this.#from = Math.max(0, from);
    this.#to = to;
    if (this.#next) await this.#fetch(this.#next.tracks);
  }

  /** Gives the place of this row, which changes when the next track begins. -1: it is not there any more. */
  watch(index: number): () => number {
    const entry = this.#next!.entries[index]!;
    return () => this.#next!.entries.indexOf(entry);
  }

  go(index: number): void { void library.api.queueGo(this.#next!.entries[index]!); }

  move(from: number, to: number): void {
    const { tracks, entries, length } = this.#next!, next = moved(entries, from, to);
    this.#next = { tracks: moved(tracks, from, to), entries: next, length };
    void noteChange(library.api.queueMove(next[to]!, next[to + 1] ?? 0));
  }
  remove(index: number): void {
    const { tracks, entries, length } = this.#next!, row = this.row(index), others = (_: number, i: number) => i !== index;
    this.#next = { tracks: tracks.filter(others), entries: entries.filter(others), length: length - (row?.length ?? 0) };
    void sayChange(messageRemovedFromQueue(row?.title ?? ''), library.api.queueRemove(entries[index]!));
  }
  clear(): void {
    this.#next = { tracks: new Uint32Array(), entries: new Uint32Array(), length: 0 };
    void sayChange(messageQueueCleared, library.api.queueClear());
  }
}

export const queue = new Queue();

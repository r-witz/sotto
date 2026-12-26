// A list of the backend for the screen. Its rows arrive in blocks, and what shows them is drawn again when they do.
import type { Id, List } from 'sotto';

export class Rows<R> {
  /** Counts the blocks that have arrived. */
  #arrived = $state.raw(0);
  /** The rows that were read last, so that a newer list can begin with the same ones. */
  #from = 0;
  #to = 0;

  constructor(readonly list: List<R>) {
    list.onrows = () => { this.#arrived++; };
  }

  get count(): number { return this.list.count; }
  id(index: number): Id { return this.list.ids[index]!; }

  /** The row, or undefined for the moment until it has arrived. */
  at(index: number): R | undefined {
    void this.#arrived;
    return this.list.row(index);
  }

  /** Fetches rows before they are needed. Resolves when they are there. */
  async ahead(from: number, to: number): Promise<void> {
    this.#from = Math.max(0, from);
    this.#to = Math.min(this.count, to);
    await this.list.load(this.#from, this.#to).catch(() => {}); // a newer list has taken its place
  }

  /** Takes the place of an older list: fetches the rows that were on the screen, so that nothing goes blank. */
  async inPlaceOf(old: Rows<R> | undefined): Promise<this> {
    if (old) await this.list.load(Math.min(old.#from, this.count), Math.min(old.#to, this.count));
    return this;
  }
}

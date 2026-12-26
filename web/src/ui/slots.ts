// Which elements show which rows of a long list. An element whose row has left the screen is used again for a new one, which costs much less than
// making another.

export interface Slot { slot: number; row: number }

export class Slots {
  /** The row of each element, by its number. */
  #rows: (number | undefined)[] = [];

  /** Shows the rows `from` to `to`, without `to`, and also `keep`: the one with the focus must not turn into another. */
  show(from: number, to: number, keep = -1): Slot[] {
    const wanted = new Set<number>();
    for (let row = from; row < to; row++) wanted.add(row);
    if (keep >= 0) wanted.add(keep);
    const free: number[] = [];
    this.#rows.forEach((row, slot) => { if (row === undefined || !wanted.delete(row)) free.push(slot); });
    for (const row of wanted) this.#rows[free.pop() ?? this.#rows.length] = row;
    for (const slot of free) this.#rows[slot] = undefined;
    while (this.#rows.length && this.#rows.at(-1) === undefined) this.#rows.pop();
    return this.#rows.flatMap((row, slot) => (row === undefined ? [] : [{ slot, row }]));
  }
}

// How a page of the library is sorted and filtered, and what is looked for in it. The browser remembers the first two for each page.
import { Filter, type Sort } from 'sotto';

export class Tools {
  readonly #name: string;
  sort = $state.raw<Sort>()!;
  filter = $state.raw<Filter>(Filter.NONE);
  find = $state.raw('');
  /** Resolves when the page shows what was chosen last. */
  ready: Promise<void> = Promise.resolve();

  constructor(name: string, sort: Sort) {
    this.#name = 'sotto.' + name;
    const [last = sort, filter = Filter.NONE] = JSON.parse(localStorage.getItem(this.#name) ?? '[]') as [Sort?, Filter?];
    this.sort = last;
    this.filter = filter;
  }

  choose(sort: Sort, filter: Filter): void {
    this.sort = sort;
    this.filter = filter;
    localStorage.setItem(this.#name, JSON.stringify([sort, filter]));
  }

  /** For Sotto.list. */
  get wanted(): { sort: Sort; filter: Filter; find: string } { return { sort: this.sort, filter: this.filter, find: this.find.trim() }; }
}

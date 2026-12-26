// How a page of the library is sorted and filtered, and what is looked for in it. It stays while the app is open.
import { Filter, type Sort } from 'sotto';

export class Tools {
  sort = $state.raw<Sort>()!;
  filter = $state.raw<Filter>(Filter.NONE);
  find = $state.raw('');
  constructor(sort: Sort) { this.sort = sort; }
  /** For Sotto.list. */
  get wanted(): { sort: Sort; filter: Filter; find: string } { return { sort: this.sort, filter: this.filter, find: this.find.trim() }; }
}

// The albums of a genre or of a decade.
import { Kind, type Album, type Tile } from 'sotto';
import { page } from '$/app/page';
import { rowsOf } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import { searchBeforeNineteenSeventy } from '$/shared/texts';
import Component from './Shelf.svelte';

export interface ShelfData { of: Tile; albums: Rows<Album> }

const shelf = (kind: typeof Kind.GENRE | typeof Kind.DECADE) => page<ShelfData>({
  component: Component,
  within: '/search',
  refresh: ['library', 'source'],
  async load(id, old) {
    const { api } = library, [all, albums] = await Promise.all([api.list(kind).then((list) => rowsOf(list)), api.list(Kind.ALBUM, { of: kind, id })]);
    const of = all.find((one) => one.id === id);
    return of ? { of, albums: await new Rows(albums).inPlaceOf(old?.albums) } : null;
  },
  title: ({ of }) => of.name || searchBeforeNineteenSeventy,
});
export const genre = shelf(Kind.GENRE);
export const decade = shelf(Kind.DECADE);

// The dialog to choose what is pinned to Home.
import { Filter, Kind, MOST_PINS, Sort, type Id, type Row } from 'sotto';
import { itemsOf, mixedRows, type Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { pinTitle } from '$/shared/texts';
import { openDialog } from '$/ui/overlay.svelte';
import ChoosePins from './ChoosePins.svelte';

/** Enough to look through. Everything else is found by its name. */
const EACH = 30;

/** Before anything is typed: the pins, what was played last, then the playlists, albums and artists. */
export async function choices(): Promise<Item[]> {
  const { api } = library;
  const [pins, recent, ...lists] = await Promise.all([
    api.pins().then(mixedRows), api.recent(EACH).then(mixedRows), api.list(Kind.PLAYLIST, { first: EACH }), api.list(Kind.ALBUM, { sort: Sort.ADDED, first: EACH }),
    api.list(Kind.ARTIST, { sort: Sort.NAME, filter: Filter.NONE, first: EACH }),
  ]);
  return named(pins, recent, lists);
}

export async function matches(name: string): Promise<Item[]> {
  const { best, albums, artists, playlists } = await library.api.search(name, EACH);
  return named([], best && best.kind !== Kind.TRACK ? [best] : [], [playlists, albums, artists]);
}

/** One list of all of them, without doubles. */
async function named(pins: Row[], first: Row[], lists: { kind: Kind; ids: Uint32Array }[]): Promise<Item[]> {
  const kinds: Kind[] = [], ids: Id[] = [];
  for (const { kind, ids: some } of lists) for (const id of some.subarray(0, EACH)) { kinds.push(kind); ids.push(id); }
  const others = await library.api.rows(Kind.MIXED, Uint32Array.from(ids), Uint8Array.from(kinds));
  const all = new Map([...pins, ...first, ...others].map((row) => [row.kind + ':' + row.id, row] as const));
  return itemsOf([...all.values()]);
}

export async function choosePins(): Promise<void> {
  const { api } = library, [items, pins] = await Promise.all([choices(), api.pins()]);
  openDialog(ChoosePins, pinTitle, { data: { items, pinned: Array.from(pins.ids, (id, i) => pins.kinds![i] + ':' + id), most: MOST_PINS } });
}

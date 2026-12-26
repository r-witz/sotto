// What Home shows.
import { Home, Kind, MOST_PINS, Sort, type Album, type Artist, type HomeSection, type Id, type Playlist } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { itemsOf, mixedRows, rowsOf, type Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import * as text from '$/shared/texts';

export type Shelf = { section: Home; title: string; /** Where "Show all" leads. */ all?: string; shown: boolean } & (
  | { kind: 'albums'; rows: Album[] }
  | { kind: 'playlists'; rows: Playlist[] }
  | { kind: 'artists'; rows: Artist[] }
);
export interface HomeData {
  /** Nothing is pinned and nothing was ever played. */
  begins: boolean;
  pins: Item[];
  recent: Item[];
  /** The sections that have something in them, also those that the user switched off. */
  shelves: Shelf[];
  /** A few albums to begin with, when there is nothing else for the top. */
  first: Album[];
}

/** As many as the widest page shows. */
const WIDEST = 7;
const FIRST = 5;
/** Tells whether the user has ever chosen the sections. */
const CHOSEN = 'home.sections';

async function shelf({ section, shown }: HomeSection): Promise<Shelf> {
  const { api } = library;
  switch (section) {
    case Home.PLAYLISTS: return { section, shown, title: text.homeYourPlaylists, all: '/playlists', kind: 'playlists', rows: await rowsOf(await api.home(section, WIDEST)) };
    case Home.ARTISTS: return { section, shown, title: text.homeYourArtists, all: '/artists', kind: 'artists', rows: await rowsOf(await api.home(section, WIDEST)) };
    case Home.ADDED: return { section, shown, title: text.homeRecentlyAdded, all: '/albums', kind: 'albums', rows: await rowsOf(await api.home(section, WIDEST)) };
    default: return { section, shown, title: section === Home.UNPLAYED ? text.homeNotPlayedYet : text.homeNotPlayedInAWhile, kind: 'albums', rows: await rowsOf(await api.home(section, WIDEST)) };
  }
}

/** Next to a sidebar with all playlists, a section of them is only shown to those who want it. */
async function order(): Promise<HomeSection[]> {
  const { api } = library, [sections, chosen] = await Promise.all([api.homeOrder(), api.note(CHOSEN)]);
  return chosen || layout.phone ? sections : sections.map((one) => (one.section === Home.PLAYLISTS ? { ...one, shown: false } : one));
}
export async function saveOrder(sections: HomeSection[]): Promise<void> {
  // Sections that are empty now keep their place at the end.
  const all = await order();
  await Promise.all([library.api.setHomeOrder([...sections, ...all.filter((one) => !sections.some(({ section }) => section === one.section))]), library.api.setNote(CHOSEN, '1')]);
}

/** What the squares at the top hold: the pins, or else what was played last. What plays now is not among them: `playing` is its album. */
export function board({ pins, recent }: HomeData, playing: Id | undefined): { pins: Item[]; few: Item[]; recent: Item[] } {
  const others = recent.filter(({ kind, id }) => kind !== Kind.ALBUM || id !== playing);
  return pins.length ? { pins, few: [], recent: others.slice(0, Math.ceil(pins.length / 3) * 3) } : { pins, few: others.slice(0, FIRST), recent: [] };
}

/** While music is being read, what is on the page stays there. `old`: what it shows now. */
export async function loadHome(old?: HomeData): Promise<HomeData> {
  const { api } = library;
  const [pins, recent] = await Promise.all([api.pins().then(mixedRows).then(itemsOf), api.recent(MOST_PINS + 1).then(mixedRows).then(itemsOf)]);
  // One thing alone may be what plays now, and is then not shown.
  const begins = !pins.length && !recent.length, first = !pins.length && recent.length < 2 ? await rowsOf(await api.list(Kind.ALBUM, { sort: Sort.ADDED, first: FIRST }), FIRST) : [];
  if (old?.shelves.length && library.scan.running) return { ...old, begins, pins, recent, first: old.first.length ? old.first : first };
  const sections = begins ? [{ section: layout.phone ? Home.PLAYLISTS : Home.ARTISTS, shown: true }] : await order();
  return { begins, pins, recent, first, shelves: (await Promise.all(sections.map(shelf))).filter(({ rows }) => rows.length) };
}

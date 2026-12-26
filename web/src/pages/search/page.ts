// The page of the search: what was found, or while nothing is typed what was found before, the genres and the decades.
import { Kind, type Album, type Artist, type Playlist, type Tile, type Track } from 'sotto';
import { page } from '$/app/page';
import { ALL, search, type Scope } from '$/app/search.svelte';
import { itemsOf, mixedRows, rowsOf, type Item } from '$/backend/items';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import { searchTitle } from '$/shared/texts';
import Component from './Search.svelte';

export interface Found {
  best: Item | undefined;
  tracks: Rows<Track>;
  albums: Album[];
  artists: Artist[];
  /** `matches`: how many of the tracks that were found are in it. 0: it was found by its name. */
  playlists: { playlist: Playlist; matches: number }[];
  /** time: when the line begins, in ms. */
  lyrics: { track: Track; line: string; time: number | null }[];
}
export interface SearchData {
  /** What was searched for, as it was typed. */
  text: string;
  scope: Scope;
  found?: Found;
  recent: Item[];
  genres: Tile[];
  decades: Tile[];
}

/** How many are shown at most of each kind: of all, and of one alone. */
const SOME = 50, MANY = 200;
/** Two rows of recent searches on the widest window. */
const RECENT = 6;

/** A track has no page. Its album has, or else its artist. */
async function withPages(items: Item[]): Promise<Item[]> {
  const tracks = await library.api.rows(Kind.TRACK, Uint32Array.from(items.filter(({ kind }) => kind === Kind.TRACK), ({ id }) => id));
  return items.map((item) => {
    const track = tracks.find(({ id }) => item.kind === Kind.TRACK && id === item.id);
    return track ? { ...item, path: track.album ? '/album/' + track.album : '/artist/' + track.artist } : item;
  });
}

async function find(words: string, scope: Scope): Promise<Found> {
  const results = await library.api.search(words, scope === ALL ? SOME : MANY);
  const [items, albums, artists, playlists, sung] = await Promise.all([
    results.best && scope === ALL ? itemsOf([results.best]).then(withPages) : [],
    rowsOf(results.albums), rowsOf(results.artists), rowsOf(results.playlists), rowsOf(results.lyrics),
  ]);
  const [best] = items;
  return {
    best, artists, tracks: new Rows(results.tracks),
    albums: albums.filter(({ id }) => best?.kind !== Kind.ALBUM || id !== best.id),
    playlists: playlists.map((playlist, i) => ({ playlist, matches: results.matches[i]! })),
    lyrics: sung.map((track, i) => ({ track, line: results.lines[i]!.text, time: results.lines[i]!.time })),
  };
}

export default page<SearchData>({
  component: Component,
  within: '/search',
  refresh: ['library', 'source', 'playlists'],
  async load() {
    const { text, scope } = search, words = text.trim(), { api } = library;
    if (words) return { text, scope, found: await find(words, scope), recent: [], genres: [], decades: [] };
    const [recent, genres, decades] = await Promise.all([api.recentSearches(), api.list(Kind.GENRE), api.list(Kind.DECADE)]);
    return { text, scope, recent: await itemsOf((await mixedRows(recent)).slice(0, RECENT)).then(withPages), genres: await rowsOf(genres), decades: await rowsOf(decades) };
  },
  title: () => searchTitle,
});

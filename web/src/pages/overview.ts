// The three pages of the library: all albums, all artists, all playlists. They differ only in what is written here.
import { Kind, Sort, type Album, type Artist, type List, type Mark, type Playlist } from 'sotto';
import { page } from '$/app/page';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import * as text from '$/shared/texts';
import { coversColumns, gridColumnGap, gridRowGap, peopleColumnGap, peopleColumns, peopleRowGap, stackRowGap, stackTop, type Columns } from '$/shared/tokens';
import Component from './Overview.svelte';
import { Tools } from './tools.svelte';

export interface Overview {
  kind: 2 | 3 | 4;
  path: string;
  title: string;
  count(n: number): string;
  /** The name of the field. */
  find: string;
  /** What it says when there is nothing. */
  none: string;
  tools: Tools;
  sorts: { value: Sort; text: string }[];
  columns: Columns;
  gap: readonly number[];
  below: readonly number[];
  /** Above the first row. */
  top?: readonly number[];
  /** The height of the two lines under a cover. */
  words: readonly number[];
}
export interface OverviewData {
  of: Overview;
  rows: Rows<Album | Artist | Playlist>;
  /** How these rows are sorted. */
  sort: Sort;
  marks: Promise<Mark[]>;
}

const overview = (of: Overview) => page<OverviewData>({
  component: Component,
  within: of.path,
  refresh: ['library', 'source', 'downloads', 'playlists', 'likes'],
  async load(_, old) {
    const { api } = library, { sort } = of.tools, list: List<Album | Artist | Playlist> = await api.list(of.kind, of.tools.wanted);
    return { of, sort, marks: api.marks(list, sort).catch(() => []), rows: await new Rows(list).inPlaceOf(old?.rows) };
  },
  title: () => of.title,
});

const added = { value: Sort.ADDED, text: text.librarySortAdded };
export const albums = overview({
  kind: Kind.ALBUM, path: '/albums', title: text.navAlbums, count: text.countAlbums, find: text.libraryFindInAlbums, none: text.libraryNoAlbums, tools: new Tools('albums', Sort.ADDED),
  sorts: [added, { value: Sort.NAME, text: text.librarySortTitle }, { value: Sort.ARTIST, text: text.librarySortArtist }, { value: Sort.YEAR, text: text.librarySortYear }],
  columns: coversColumns, gap: gridColumnGap, below: gridRowGap, words: [45, 48, 48],
});
export const artists = overview({
  kind: Kind.ARTIST, path: '/artists', title: text.navArtists, count: text.countArtists, find: text.libraryFindInArtists, none: text.libraryNoArtists, tools: new Tools('artists', Sort.NAME),
  sorts: [{ value: Sort.NAME, text: text.librarySortName }, added, { value: Sort.COUNT, text: text.librarySortMostAlbums }],
  columns: peopleColumns, gap: peopleColumnGap, below: peopleRowGap, top: [4, 0, 0], words: [43, 48, 48],
});
export const playlists = overview({
  kind: Kind.PLAYLIST, path: '/playlists', title: text.navPlaylists, count: text.countPlaylists, find: text.libraryFindInPlaylists, none: text.libraryNoPlaylists,
  tools: new Tools('playlists', Sort.OWN), sorts: [],
  columns: coversColumns, gap: gridColumnGap, below: [stackRowGap, stackRowGap, stackRowGap], top: [stackTop, stackTop, stackTop], words: [45, 48, 48],
});

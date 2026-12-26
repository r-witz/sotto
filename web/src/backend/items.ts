// Things of several kinds in one list: pins, what was played last, recent searches. What they are called, what they show and where they lead.
import { Kind, LIKED, type Id, type List, type Playlist, type Row } from 'sotto';
import { albumArtist } from '$/app/names';
import { library } from './library.svelte';
import * as text from '$/shared/texts';

export interface Item {
  /** The kind and the id. */
  key: string;
  kind: Kind;
  id: Id;
  title: string;
  /** The artist of an album or a track; otherwise what it is. */
  detail: string;
  cover: Id;
  /** For playlists, which show four covers. */
  playlist: Playlist | undefined;
  /** The address of its page. */
  path: string;
  /** In seconds since 1970, 0: not known. */
  played: number;
}

const kinds: Partial<Record<Kind, [path: string, detail: string]>> = {
  [Kind.ALBUM]: ['/album/', ''], [Kind.ARTIST]: ['/artist/', text.kindArtist], [Kind.PLAYLIST]: ['/playlist/', text.kindPlaylist],
};

/** The rows of a short list, or the first few of a long one. */
export async function rowsOf<R>(list: List<R>, most = list.count): Promise<R[]> {
  const count = Math.min(most, list.count);
  await list.load(0, count);
  return Array.from({ length: count }, (_, i) => list.row(i)!);
}

/** For pins, what was played last, and the like. */
export const mixedRows = (list: List<Row>): Promise<Row[]> => library.api.rows(Kind.MIXED, list.ids, list.kinds!);

export async function itemsOf(all: readonly Row[]): Promise<Item[]> {
  const rows = all.filter((row) => row.kind), playlists = await library.api.rows(Kind.PLAYLIST, Uint32Array.from(rows.filter(({ kind }) => kind === Kind.PLAYLIST), ({ id }) => id));
  return rows.map(({ kind, id, title, subtitle, severalArtists, cover, played }) => {
    const [path, detail] = kinds[kind] ?? ['/track/', ''], playlist = playlists.find((one) => kind === Kind.PLAYLIST && one.id === id);
    const known = kind === Kind.PLAYLIST && id === LIKED ? text.playlistLiked : kind === Kind.ARTIST ? title || text.unknownArtist : title || text.unknownAlbum;
    return { key: kind + ':' + id, kind, id, cover, played, title: known, detail: detail || albumArtist({ artistName: subtitle, severalArtists }), path: path + id, playlist };
  });
}

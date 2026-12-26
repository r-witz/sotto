import { Kind, type Album, type Track } from 'sotto';
import { page } from '$/app/page';
import { albumTitle } from '$/app/names';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import Component from './Album.svelte';

export interface Disc { number: number; from: number; to: number }
export interface AlbumData {
  album: Album;
  tracks: Rows<Track>;
  /** The parts of the list that belong to each disc. */
  discs: Disc[];
  similar: Album[];
}

/** As many as the widest page shows. */
const SIMILAR = 7;

function split(tracks: Rows<Track>): Disc[] {
  const discs: Disc[] = [];
  for (let i = 0; i < tracks.count; i++) {
    const { disc } = tracks.at(i)!, last = discs.at(-1);
    if (last?.number === disc) last.to = i + 1; else discs.push({ number: disc, from: i, to: i + 1 });
  }
  return discs;
}

export default page<AlbumData>({
  component: Component,
  within: '/albums',
  refresh: ['library', 'source', 'likes', 'downloads'],
  async load(id) {
    const { api } = library, ids = Uint32Array.of(id);
    const [[album], list, similar] = await Promise.all([api.rows(Kind.ALBUM, ids), api.list(Kind.TRACK, { of: Kind.ALBUM, id }), api.similar(Kind.ALBUM, id, SIMILAR)]);
    if (!album?.id) return null;
    await Promise.all([list.load(0, list.count), similar.load(0, similar.count)]);
    const tracks = new Rows(list);
    return { album, tracks, discs: split(tracks), similar: Array.from({ length: similar.count }, (_, i) => similar.row(i)!) };
  },
  title: ({ album }) => albumTitle(album),
  cover: ({ album }) => album.cover,
});

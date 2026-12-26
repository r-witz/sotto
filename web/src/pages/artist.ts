import { Filter, Kind, type Album, type Artist, type Track } from 'sotto';
import { page } from '$/app/page';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import { unknownArtist } from '$/shared/texts';
import Component from './Artist.svelte';

export interface ArtistData {
  artist: Artist;
  most: Rows<Track>;
  albums: Rows<Album>;
  /** The tracks that are on none of the albums. */
  alone: Rows<Track>;
  similar: Artist[];
}

const MOST = 5;
/** As many as the widest page shows. */
const SIMILAR = 7;

export default page<ArtistData>({
  component: Component,
  within: '/artists',
  refresh: ['library', 'source', 'likes', 'downloads'],
  async load(id, old) {
    const { api } = library, of = { of: Kind.ARTIST, id };
    const [[artist], most, albums, alone, similar] = await Promise.all([
      api.rows(Kind.ARTIST, Uint32Array.of(id)), api.mostPlayed(id, MOST), api.list(Kind.ALBUM, of), api.list(Kind.TRACK, { ...of, filter: Filter.ALONE }), api.similar(Kind.ARTIST, id, SIMILAR),
    ]);
    if (!artist?.id) return null;
    await similar.load(0, similar.count);
    return {
      artist, most: new Rows(most), albums: await new Rows(albums).inPlaceOf(old?.albums), alone: await new Rows(alone).inPlaceOf(old?.alone),
      similar: Array.from({ length: similar.count }, (_, i) => similar.row(i)!),
    };
  },
  title: ({ artist }) => artist.name || unknownArtist,
  cover: ({ artist }) => artist.cover,
});

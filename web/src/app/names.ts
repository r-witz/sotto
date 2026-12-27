// What things are called, where the backend leaves it to the app: sound formats, albums without an artist, the liked tracks.
import { Codec, LIKED, Source, type Album, type Artist, type Format, type Playlist } from 'sotto';
import { quality, qualityLong, type Quality } from '$/shared/format';
import * as text from '$/shared/texts';

const codecs = {
  [Codec.UNKNOWN]: text.formatOther, [Codec.PCM]: text.formatPcm, [Codec.FLAC]: text.formatFlac, [Codec.ALAC]: text.formatAlac, [Codec.WAVPACK]: text.formatWavpack,
  [Codec.APE]: text.formatApe, [Codec.DSD]: text.formatDsd, [Codec.MP3]: text.formatMp3, [Codec.AAC]: text.formatAac, [Codec.VORBIS]: text.formatVorbis,
  [Codec.OPUS]: text.formatOpus, [Codec.WMA]: text.formatWma, [Codec.OTHER]: text.formatOther,
};
const known = ({ codec, bits, rate, kbps, lossless }: Format): Quality => ({ codec: codecs[codec], bits: lossless ? bits : 0, rate, kbps });

/** Such as FLAC 24/96. */
export const shortFormat = (format: Format): string => quality(known(format));
/** Such as FLAC, 24-bit, 96 kHz. */
export const longFormat = (format: Format): string => qualityLong(known(format));

const sources = {
  [Source.NONE]: text.sourceLocal, [Source.LOCAL]: text.sourceLocal, [Source.NAVIDROME]: text.sourceNavidrome, [Source.JELLYFIN]: text.sourceJellyfin, [Source.PLEX]: text.sourcePlex,
  [Source.HIFI]: text.sourceHifi,
};
export const sourceName = (type: Source): string => sources[type];

export const albumArtist = ({ severalArtists, artistName }: Pick<Album, 'severalArtists' | 'artistName'>): string => artistName || (severalArtists ? text.unknownVariousArtists : text.unknownArtist);
/** Track, or what else has an artist. */
export const artistOf = ({ artistName }: { artistName: string }): string => artistName || text.unknownArtist;
/** What an artist has. Some have only tracks that belong to no album. */
export const artistDetail = ({ albums, tracks }: Pick<Artist, 'albums' | 'tracks'>): string => (albums ? text.countAlbums(albums) : text.countTracks(tracks));
export const albumTitle = ({ title }: Pick<Album, 'title'>): string => title || text.unknownAlbum;

const months = [
  text.monthJanuary, text.monthFebruary, text.monthMarch, text.monthApril, text.monthMay, text.monthJune, text.monthJuly, text.monthAugust, text.monthSeptember, text.monthOctober,
  text.monthNovember, text.monthDecember,
];
/** Such as March 2025, for a time in seconds since 1970. */
export function month(seconds: number): string {
  const date = new Date(seconds * 1000);
  return text.monthInYear(months[date.getMonth()]!, String(date.getFullYear()));
}

export const playlistTitle = ({ id, title }: Pick<Playlist, 'id' | 'title'>): string => (id === LIKED ? text.playlistLiked : title);

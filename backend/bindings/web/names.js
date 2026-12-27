// The constants of sotto.h that a page needs. test/names.mjs compares them with include/sotto.wasm32.json.
const count = (first, ...names) => Object.freeze(Object.fromEntries(names.map((name, i) => [name, first + i])));

export const Problem = Object.freeze({ OK: 0, BAD_ARGUMENT: -1, NO_MEMORY: -2, NO_SPACE: -3, NOT_FOUND: -4, NOT_ALLOWED: -5, BAD_FILE: -6, NO_CONNECTION: -7, SIGN_IN: -8, SERVER: -9,
  NO_OUTPUT: -10, IN_USE: -11, NOT_SUPPORTED: -12, NOT_TRUSTED: -13 });
export const Kind = count(0, 'NOTHING', 'TRACK', 'ALBUM', 'ARTIST', 'PLAYLIST', 'GENRE', 'DECADE', 'EVERYTHING', 'MIXED');
export const Event = count(1, 'SOURCE', 'SIGN_IN', 'LIBRARY', 'SCAN', 'TRACK', 'PLAYER', 'QUEUE', 'OUTPUTS', 'LIKES', 'PLAYLISTS', 'HOME', 'PICTURE', 'LYRICS', 'DOWNLOADS', 'PROBLEM', 'COVERS');
export const Source = count(0, 'NONE', 'LOCAL', 'NAVIDROME', 'JELLYFIN', 'PLEX', 'HIFI');
export const Sort = count(0, 'OWN', 'ADDED', 'NAME', 'ARTIST', 'YEAR', 'COUNT');
export const Filter = count(0, 'NONE', 'HERE', 'HIRES', 'ALONE');
export const Codec = count(0, 'UNKNOWN', 'PCM', 'FLAC', 'ALAC', 'WAVPACK', 'APE', 'DSD', 'MP3', 'AAC', 'VORBIS', 'OPUS', 'WMA', 'OTHER');
export const Home = count(0, 'ADDED', 'PLAYLISTS', 'UNPLAYED', 'FORGOTTEN', 'ARTISTS');
export const Repeat = count(0, 'OFF', 'ALL', 'ONE');
export const Path = Object.freeze({ LOSSY: 1, CONVERTED: 2, VOLUME: 4, SAME_VOLUME: 8, EQUALISER: 16, CROSSFADE: 32, RESAMPLED: 64, CHANNELS: 128, FEWER_BITS: 256, MIXER: 512, DAMAGED: 1024, NOT_KNOWN: 2048,
  DOP: 4096, FROM_DSD: 8192, DSD_REFUSED: 16384 });
export const Dsd = count(0, 'CONVERT', 'DOP');
export const LIKED = 1, ANY = 0xffffffff, MOST_PINS = 9;

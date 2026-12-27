// The types of sotto.js. include/sotto.h explains every function and field. The comments here describe only what is different in a page.
//
// Every function that returns a Promise runs in the Worker, in the order of the calls. A problem rejects the promise with a SottoError. Something that does
// not exist is not a problem: the promise then resolves to null.
export type Id = number;
/** The number of a change, for undo(). 0 when nothing changed, or when the change cannot be undone. */
export type Change = number;

type Values<T> = T[keyof T];
export declare const Problem: { readonly OK: 0; readonly BAD_ARGUMENT: -1; readonly NO_MEMORY: -2; readonly NO_SPACE: -3; readonly NOT_FOUND: -4; readonly NOT_ALLOWED: -5; readonly BAD_FILE: -6;
  readonly NO_CONNECTION: -7; readonly SIGN_IN: -8; readonly SERVER: -9; readonly NO_OUTPUT: -10; readonly IN_USE: -11; readonly NOT_SUPPORTED: -12; readonly NOT_TRUSTED: -13 };
export declare const Kind: { readonly NOTHING: 0; readonly TRACK: 1; readonly ALBUM: 2; readonly ARTIST: 3; readonly PLAYLIST: 4; readonly GENRE: 5; readonly DECADE: 6; readonly EVERYTHING: 7; readonly MIXED: 8 };
export declare const Event: { readonly SOURCE: 1; readonly SIGN_IN: 2; readonly LIBRARY: 3; readonly SCAN: 4; readonly TRACK: 5; readonly PLAYER: 6; readonly QUEUE: 7; readonly OUTPUTS: 8; readonly LIKES: 9;
  readonly PLAYLISTS: 10; readonly HOME: 11; readonly PICTURE: 12; readonly LYRICS: 13; readonly DOWNLOADS: 14; readonly PROBLEM: 15; readonly COVERS: 16 };
export declare const Source: { readonly NONE: 0; readonly LOCAL: 1; readonly NAVIDROME: 2; readonly JELLYFIN: 3; readonly PLEX: 4; readonly HIFI: 5 };
export declare const Sort: { readonly OWN: 0; readonly ADDED: 1; readonly NAME: 2; readonly ARTIST: 3; readonly YEAR: 4; readonly COUNT: 5 };
export declare const Filter: { readonly NONE: 0; readonly HERE: 1; readonly HIRES: 2; readonly ALONE: 3 };
export declare const Codec: { readonly UNKNOWN: 0; readonly PCM: 1; readonly FLAC: 2; readonly ALAC: 3; readonly WAVPACK: 4; readonly APE: 5; readonly DSD: 6; readonly MP3: 7; readonly AAC: 8; readonly VORBIS: 9;
  readonly OPUS: 10; readonly WMA: 11; readonly OTHER: 12 };
export declare const Home: { readonly ADDED: 0; readonly PLAYLISTS: 1; readonly UNPLAYED: 2; readonly FORGOTTEN: 3; readonly ARTISTS: 4 };
export declare const Repeat: { readonly OFF: 0; readonly ALL: 1; readonly ONE: 2 };
/** The bits of PathState.steps. */
export declare const Path: { readonly LOSSY: 1; readonly CONVERTED: 2; readonly VOLUME: 4; readonly SAME_VOLUME: 8; readonly EQUALISER: 16; readonly CROSSFADE: 32; readonly RESAMPLED: 64; readonly CHANNELS: 128;
  readonly FEWER_BITS: 256; readonly MIXER: 512; readonly DAMAGED: 1024; readonly NOT_KNOWN: 2048; readonly DOP: 4096; readonly FROM_DSD: 8192; readonly DSD_REFUSED: 16384 };
export declare const Dsd: { readonly CONVERT: 0; readonly DOP: 1 };
export type Problem = Values<typeof Problem>;
export type Kind = Values<typeof Kind>;
export type Source = Values<typeof Source>;
export type Sort = Values<typeof Sort>;
export type Filter = Values<typeof Filter>;
export type Codec = Values<typeof Codec>;
export type Home = Values<typeof Home>;
export type Repeat = Values<typeof Repeat>;
export type Dsd = Values<typeof Dsd>;
/** The playlist of liked tracks. */
export declare const LIKED: 1;
/** Any track to start with, for play(). */
export declare const ANY: 0xffffffff;
export declare const MOST_PINS: 9;

export interface Format { codec: Codec; rate: number; bits: number; channels: number; kbps: number; lossless: boolean }
export interface Track {
  id: Id; album: Id; artist: Id; cover: Id; title: string; artistName: string; albumTitle: string; length: number; disc: number; number: number; year: number; plays: number;
  liked: boolean; here: boolean; gone: boolean; format: Format;
}
export interface Album {
  id: Id; artist: Id; cover: Id; title: string; artistName: string; genre: string; label: string; year: number; tracks: number; discs: number; length: number; added: number;
  liked: boolean; here: boolean; format: Format;
  /** By several artists: write "Various artists". If this is false and artist is 0, no artist is known. */ severalArtists: boolean;
}
export interface Artist { id: Id; cover: Id; name: string; genres: string; albums: number; tracks: number }
export interface Playlist { id: Id; title: string; tracks: number; length: number; covers: number; cover: Id[]; canEdit: boolean }
/** A genre or a decade. */
export interface Tile { kind: Kind; id: Id; name: string; albums: number; cover: Id }
/** A row of a list with items of several kinds. */
export interface Row { kind: Kind; id: Id; cover: Id; count: number; title: string; subtitle: string; /** As in Album. */ severalArtists: boolean;
  /** When it was last played from, in seconds since 1970, for what is in recent(). 0: not known. */ played: number }
export interface RowOf { 1: Track; 2: Album; 3: Artist; 4: Playlist; 5: Tile; 6: Tile; 8: Row }

/** The items of a list never change. Request a new list when an event says that lists have changed. */
export declare class List<R> {
  readonly kind: Kind;
  readonly count: number;
  readonly ids: Uint32Array;
  /** The kind of each item. Only when `kind` is MIXED. */
  readonly kinds: Uint8Array | null;
  /** The row, or undefined while it is being fetched. onrows is called when it has arrived. */
  row(index: number): R | undefined;
  /** Resolves when all of these rows have arrived. */
  load(from: number, to: number): Promise<void>;
  onrows: ((from: number, to: number) => void) | null;
}
/** The first item that a mark stands for, and by name or artist the first letter as a capital ('#' for digits and signs) in the form of codePointAt(); by
 * year or date added the year; by count the number of albums. 0: none of these, such as an unknown year or a Chinese name. */
export interface Mark { index: number; value: number }
export interface Results {
  best: Row | null; tracks: List<Track>; albums: List<Album>; artists: List<Artist>; playlists: List<Playlist>;
  /** For each of `playlists`, how many of `tracks` it holds. 0: it was found by its title. */
  matches: Uint32Array;
  /** Tracks that match only in their lyrics. */
  lyrics: List<Track>;
  /** For each of `lyrics`, the matching line: its number, the line itself, and when it begins, in ms (null: not known). */
  lines: { index: number; text: string; time: number | null }[];
}

export interface SourceState { type: Source; name: string; address: string; user: string; canDownload: boolean; canChooseQuality: boolean; savesAlbums: boolean; connected: boolean }
export interface ScanState { running: boolean; done: number; total: number; added: number; changed: number; removed: number; unreadable: number; problem: Problem }
export interface SignInState { type: Source; running: boolean; problem: Problem; code: string; link: string }
/** `position` is that at the time `at`, on the library's own clock, not Date. Sotto.position() gives the position now. */
export interface PlayerState {
  playing: boolean; waiting: boolean; track: Id; entry: number; length: number; position: number; at: number; volume: number; muted: boolean; repeat: Repeat; shuffle: boolean;
  canNext: boolean; canPrevious: boolean; fromKind: Kind; from: Id;
}
export interface SoundState { sameVolume: boolean; crossfade: number; quality: number; qualityMobile: number; direct: boolean }
export interface PathState { file: Format; rate: number; bits: number; channels: number; steps: number; exact: boolean }
export interface DownloadState { tracks: number; done: number; bytes: number; bytesDone: number; running: boolean; problem: Problem;
  /** It is running, but waits for a connection that is not metered. */ waiting: boolean }
/** The queue in playing order, with past tracks first. Right after more than 512 tracks were shuffled, it may be incomplete and end 64 or more tracks after
 * the current one. The event 'queue' follows once it is complete: read it again then. */
export interface Queue { current: number; tracks: Uint32Array; entries: Uint32Array }
/** The colours are 0xRRGGBB. */
export interface Look { fill: number; line: number; text: number; onFill: number; opacity: number; backdrop: ImageBitmap }
export interface Lyrics { /** In ms, or null when the times are unknown. */ times: Uint32Array | null; lines: string[] }
export interface HomeSection { section: Home; shown: boolean }

/** A folder that the user chose. Pass it to addFolder. */
export type Folder = { name: string; handle: FileSystemDirectoryHandle } | { name: string; files: [path: string, file: File][] };
/** The state of a folder:
 * - waits: the browser has to be asked for permission again, see allowFolder.
 * - choose: the browser did not remember the folder, so the user has to choose it again (addFolder). Until then its tracks cannot be played, and new files
 *   are not found.
 * - reads: the files are being listed.
 * - ready: the folder can be used.
 * - missing: the folder could not be read. */
export interface FolderState { name: string; state: 'waits' | 'choose' | 'reads' | 'ready' | 'missing'; /** Only when the browser remembers it. */ handle?: FileSystemDirectoryHandle }
/** Whether the browser remembers folders after a reload. Where it does not, the user has to choose them again. The library still knows their tracks. */
export declare const canRemember: boolean;
/** Lets the user choose a folder. Resolves to null when nothing was chosen. Call it from a click. On Linux, Chromium leaves out files with `:`, `?` and some
 * other characters in their names. With every = true nothing is left out, but the folder is not remembered. */
export declare function pick(every?: boolean): Promise<Folder | null>;
/** The folders that the user dropped on the page. Call it inside the drop event. */
export declare function dropped(event: DragEvent): Promise<Folder[]>;
/** The files of an <input type="file">, with or without webkitdirectory. */
export declare function fromList(list: FileList): Folder | null;

/** Shows the music in the media panel of the browser and the system, and makes the media keys work (Media Session). Call it once, after open(). Returns a
 * function that ends it; call that before close(). side: of the cover, in pixels. */
export declare function showPlaying(sotto: Sotto, options?: { side?: number }): () => void;

export interface Options {
  /** The URLs of sotto.wasm, aeffmpeg.wasm and sotto.wasm32.json. By default they are where the project has them. */
  program?: string | URL; ffmpeg?: string | URL; layout?: string | URL;
  /** The name of the folder in the private storage of the page. */
  folder?: string;
  /** The name that servers show for this device. */
  device?: string;
  /** Limits the space for pictures and streamed music. 0 stands for 1 GB. */
  cacheBytes?: number;
  /** Limits the memory, in bytes, for pictures that were made and may be asked for again. 0 stands for 64 MB. A page that keeps its ImageBitmaps needs 8 MB. */
  pictureMemory?: number;
  /** Options for SoundPage in page.js. In onopen you can connect more nodes, for example an AnalyserNode. */
  sound?: { onopen?(context: AudioContext, node: AudioWorkletNode): void | Promise<void> };
}
export interface EventInfo { type: Values<typeof Event>; problem: Problem; kind: Kind; id: Id }
export interface Events {
  source: EventInfo; sign_in: EventInfo; library: EventInfo; scan: EventInfo; track: EventInfo; player: EventInfo; queue: EventInfo; outputs: EventInfo; likes: EventInfo; playlists: EventInfo;
  home: EventInfo; picture: EventInfo; lyrics: EventInfo; downloads: EventInfo; problem: EventInfo;
  /** A cover has a new picture but keeps its id. Drop the ImageBitmap and the look that you stored for it. id 0 stands for all covers. */
  covers: EventInfo;
  /** The state of the sound. blocked: the browser wants a click or a key first. */
  output: 'blocked' | 'running' | 'stopped';
  folders: FolderState[];
  persisted: boolean;
  /** The library has stopped after an error and answers no more calls. Everything that was saved is there when it is opened again. */
  crash: string;
}
export declare class SottoError extends Error { readonly problem: Problem }

export declare class Sotto {
  /** Rejects with IN_USE when another tab has the library open, and with NOT_ALLOWED when the browser gives this page no storage or the storage fails. It
   * never opens an empty library in place of one that could not be read. */
  static open(options?: Options): Promise<Sotto>;
  /** Saves and ends the Worker. A page that closes without this loses at most the changes of its last 300 ms. */
  close(): Promise<void>;
  on<T extends keyof Events>(type: T, f: (what: Events[T]) => void): () => void;

  // These are always available, and updated before their event is sent.
  readonly source: SourceState;
  readonly scanState: ScanState;
  readonly signInState: SignInState;
  readonly player: PlayerState;
  readonly sound: SoundState;
  readonly output: Events['output'];
  readonly folders: FolderState[];
  /** Whether the page is cross-origin isolated. If so, the audio thread renders from shared memory. Otherwise the Worker sends the sound in blocks. */
  readonly isolated: boolean;
  /** Whether the browser has promised to keep the library even when the disk is nearly full. addFolder and signIn ask for it, and the event 'persisted' has
   * the answer. */
  readonly persisted: boolean;
  /** Asks for that again. Firefox asks the user. Other browsers decide on their own: Chromium agrees for pages that are installed, bookmarked or used often. */
  persist(): Promise<boolean>;
  /** The playing position now, in ms. */
  position(): number;

  addFolder(folder: Folder): Promise<void>;
  removeFolder(name: string): Promise<void>;
  /** Asks the browser again for a folder in the state 'waits'. Call it from a click. */
  allowFolder(name: string): Promise<void>;
  useFiles(): Promise<number>;
  useServer(type: Source): Promise<number>;
  known(type: Source): Promise<SourceState | null>;
  /** thorough: reads every file again, even when its size and date are the same. */
  scan(thorough?: boolean): Promise<number>;
  signIn(type: Source, address: string, user: string, password: string): Promise<number>;
  cancelSignIn(): Promise<void>;
  signOut(type: Source): Promise<void>;

  /** first: how many rows come with the list, 100 by default. */
  list<K extends keyof RowOf>(what: K, options?: { of?: Kind; id?: Id; sort?: Sort; filter?: Filter; find?: string; first?: number }): Promise<List<RowOf[K]>>;
  /** The rows of known ids, in one request. For items of several kinds, pass MIXED and the kind of each. */
  rows<K extends keyof RowOf>(kind: K, ids: Uint32Array, kinds?: Uint8Array): Promise<RowOf[K][]>;
  mostPlayed(artist: Id, limit?: number): Promise<List<Track>>;
  similar<K extends 2 | 3>(kind: K, id: Id, limit?: number): Promise<List<RowOf[K]>>;
  /** How long these tracks are together, in ms. What is still to come: `lengthOf(queue.tracks.subarray(queue.current + 1))`. */
  lengthOf(tracks: ArrayLike<Id>): Promise<number>;
  /** Where each letter or year begins in a list that was requested with this sort, for a fast scroll bar. Sort.OWN has no marks. */
  marks(list: List<unknown>, sort: Sort): Promise<Mark[]>;
  recentSearches(): Promise<List<Row>>;
  pins(): Promise<List<Row>>;
  recent(limit?: number): Promise<List<Row>>;
  home<H extends Home>(section: H, limit?: number): Promise<List<H extends 1 ? Playlist : H extends 4 ? Artist : Album>>;
  search(text: string, limit?: number, first?: number): Promise<Results>;
  /** The parts of `text` that a search for `query` matches, as pairs of start and length in characters. */
  highlight(text: string, query: string): Promise<number[]>;
  rememberSearch(kind: Kind, id: Id): Promise<void>;
  forgetSearch(kind: Kind, id: Id): Promise<Change>;
  trackPath(track: Id): Promise<string>;

  undo(change: Change): Promise<number>;
  like(kind: Kind, id: Id, liked: boolean): Promise<Change>;
  newPlaylist(title: string): Promise<Id>;
  renamePlaylist(playlist: Id, title: string): Promise<Change>;
  deletePlaylist(playlist: Id): Promise<Change>;
  playlistAdd(playlist: Id, kind: Kind, id: Id): Promise<Change>;
  playlistRemove(playlist: Id, index: number, count: number): Promise<Change>;
  playlistMove(playlist: Id, from: number, to: number): Promise<Change>;
  pin(kind: Kind, id: Id, pinned: boolean): Promise<Change>;
  movePin(from: number, to: number): Promise<Change>;
  homeOrder(): Promise<HomeSection[]>;
  setHomeOrder(order: HomeSection[]): Promise<void>;
  download(kind: Kind, id: Id, keep: boolean): Promise<Change>;
  downloadState(kind: Kind, id: Id): Promise<DownloadState>;
  note(key: string): Promise<string>;
  setNote(key: string, value: string): Promise<void>;

  play(kind: Kind, id: Id, start: number, shuffle: boolean): Promise<number>;
  playTracks(tracks: ArrayLike<Id>, options?: { start?: number; shuffle?: boolean; from?: Kind; fromId?: Id }): Promise<void>;
  playNext(kind: Kind, id: Id): Promise<Change>;
  playLast(kind: Kind, id: Id): Promise<Change>;
  setPlaying(playing: boolean): Promise<void>;
  next(): Promise<void>;
  previous(): Promise<void>;
  seek(position: number): Promise<void>;
  setRepeat(repeat: Repeat): Promise<void>;
  setShuffle(shuffle: boolean): Promise<void>;
  queue(): Promise<Queue>;
  queueGo(entry: number): Promise<void>;
  queueRemove(entry: number): Promise<Change>;
  /** Moves an entry in front of the entry `before`. 0 moves it to the end. */
  queueMove(entry: number, before: number): Promise<Change>;
  queueClear(): Promise<Change>;

  setVolume(volume: number): Promise<void>;
  setMuted(muted: boolean): Promise<void>;
  equaliser(): Promise<number[]>;
  setEqualiser(db: ArrayLike<number>): Promise<void>;
  setSound(changes: Partial<SoundState>): Promise<SoundState>;
  setMetered(metered: boolean): Promise<void>;
  path(): Promise<PathState>;
  /** Always CONVERT in a browser. */
  dsd(output: string): Promise<Dsd>;
  /** Rejects DOP with NOT_SUPPORTED, because no browser sends the samples unchanged. */
  setDsd(output: string, how: Dsd): Promise<number>;

  /** A cover as a square of `side` physical pixels, or null when there is no picture. Call close() on it when you no longer draw it. It is not cached here:
   * if you store it, listen to the event 'covers'.
   *
   * Abort `signal` when the row is scrolled away. Otherwise every cover that was ever requested is still waited for. The promise then rejects with the
   * reason of the signal, an AbortError. */
  cover(cover: Id, side: number, options?: { signal?: AbortSignal }): Promise<ImageBitmap | null>;
  look(cover: Id, light: boolean, options?: { signal?: AbortSignal }): Promise<Look | null>;
  lyrics(track: Id): Promise<Lyrics | null>;
}

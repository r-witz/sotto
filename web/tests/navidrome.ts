// A small Navidrome server for the tests, which can be made to go wrong: 3 albums of 4 tracks, each a quiet tone of 30 seconds.
import { createHash } from 'node:crypto';
import { createServer, type Server, type ServerResponse } from 'node:http';
import type { AddressInfo, Socket } from 'node:net';

export const PASSWORD = 'secret';
export type Mode =
  | 'ok'
  /** Nobody is there. */
  | 'gone'
  /** It lets no other website in. */
  | 'closed'
  /** The password is not right any more. */
  | 'refuses';

const ALBUMS = ['First', 'Second', 'Third'], TRACKS = 4, RATE = 8000, SECONDS = 30;

function tone(): Buffer {
  const size = RATE * SECONDS * 2, wav = Buffer.alloc(44 + size);
  wav.write('RIFF', 0); wav.writeUInt32LE(36 + size, 4); wav.write('WAVEfmt ', 8); wav.writeUInt32LE(16, 16); wav.writeUInt16LE(1, 20); wav.writeUInt16LE(1, 22);
  wav.writeUInt32LE(RATE, 24); wav.writeUInt32LE(RATE * 2, 28); wav.writeUInt16LE(2, 32); wav.writeUInt16LE(16, 34); wav.write('data', 36); wav.writeUInt32LE(size, 40);
  for (let i = 0; i < size / 2; i++) wav.writeInt16LE(Math.round(Math.sin(i / 5) * 300), 44 + i * 2);
  return wav;
}
const sound = tone();
const albums = ALBUMS.map((name, i) => ({ id: 'a' + i, name, artist: 'Somebody', artistId: 'r0', songCount: TRACKS, duration: TRACKS * SECONDS, created: '2026-01-0' + (i + 1) + 'T00:00:00Z' }));
const songs = albums.flatMap((album, i) => Array.from({ length: TRACKS }, (_, n) => ({
  id: `s${i}${n}`, title: `${album.name} ${n + 1}`, album: album.name, albumId: album.id, artist: album.artist, artistId: album.artistId, track: n + 1, duration: SECONDS,
  suffix: 'wav', contentType: 'audio/wav', size: sound.length,
})));

export class Navidrome {
  mode: Mode = 'ok';
  /** How often a file was asked for. */
  files = 0;
  readonly #server: Server;
  readonly #sockets = new Set<Socket>();

  private constructor() {
    this.#server = createServer((request, response) => {
      let body = '';
      request.on('data', (part: Buffer) => { body += part.toString(); }).on('end', () => this.#answer(new URL(request.url!, 'http://localhost'), body, request.headers.range, request.method === 'OPTIONS', response));
    });
    this.#server.on('connection', (socket: Socket) => {
      if (this.mode === 'gone') return void socket.destroy();
      this.#sockets.add(socket);
      socket.on('close', () => this.#sockets.delete(socket));
    });
  }

  static start(): Promise<Navidrome> {
    const made = new Navidrome();
    return new Promise((done) => { made.#server.listen(0, '127.0.0.1', () => done(made)); });
  }
  get address(): string { return 'localhost:' + (this.#server.address() as AddressInfo).port; }
  become(mode: Mode): void { this.mode = mode; if (mode === 'gone') this.#hangUp(); }
  stop(): void { this.#hangUp(); this.#server.close(); }
  #hangUp(): void { for (const socket of this.#sockets) socket.destroy(); }

  #answer(url: URL, body: string, range: string | undefined, asks: boolean, response: ServerResponse): void {
    if (this.mode !== 'closed') response.setHeader('Access-Control-Allow-Origin', '*').setHeader('Access-Control-Allow-Headers', '*').setHeader('Access-Control-Expose-Headers', '*');
    if (asks) return void response.writeHead(204).end();
    const call = url.pathname.replace(/^\/rest\/|\.view$/g, ''), args = new URLSearchParams([...url.searchParams, ...new URLSearchParams(body)]);
    if (call === 'stream' || call === 'download') {
      this.files++;
      const [, from, to] = /bytes=(\d+)-(\d*)/.exec(range ?? '') ?? [], first = Number(from ?? 0), last = to ? Math.min(Number(to), sound.length - 1) : sound.length - 1;
      response.writeHead(range ? 206 : 200, { 'Content-Type': 'audio/wav', 'Accept-Ranges': 'bytes', ...(range ? { 'Content-Range': `bytes ${first}-${last}/${sound.length}` } : {}) });
      return void response.end(sound.subarray(first, last + 1));
    }
    const right = createHash('md5').update(PASSWORD + args.get('s')).digest('hex') === args.get('t');
    const from = (name: string) => Number(args.get(name) ?? 0);
    const answers: Record<string, () => object> = {
      getScanStatus: () => ({ scanStatus: { scanning: false, count: songs.length, lastScan: '2026-01-01T00:00:00Z' } }),
      getPlaylists: () => ({ playlists: { playlist: [] } }),
      getStarred2: () => ({ starred2: {} }),
      getAlbumList2: () => ({ albumList2: { album: albums.slice(from('offset'), from('offset') + (from('size') || 10)) } }),
      search3: () => ({ searchResult3: { song: songs.slice(from('songOffset'), from('songOffset') + from('songCount')) } }),
    };
    const base = { version: '1.16.1', type: 'navidrome', serverVersion: '0.66.0', openSubsonic: true };
    const says = this.mode === 'refuses' || !right ? { status: 'failed', ...base, error: { code: 40, message: 'Wrong username or password' } } : { status: 'ok', ...base, ...answers[call]?.() };
    response.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify({ 'subsonic-response': says }));
  }
}

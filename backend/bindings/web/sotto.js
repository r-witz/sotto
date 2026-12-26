// The library for a page. Everything runs in a Worker, so most calls return a promise. The state that a page draws all the time (player, source, scan and
// others) is always here, without a call.
//
// include/sotto.h explains every function. sotto.d.ts has the types.
import { SoundPage } from './page.js';
import { Remembered } from './folders.js';
import { Event, Kind, Problem, Sort } from './names.js';
export * from './names.js';
export { pick, dropped, fromList, canRemember } from './folders.js';
export { showPlaying } from './session.js';

const PART = 50; // files passed to the Worker at once. Each takes up to 0.3 ms, so 20,000 together would block the page or the Worker for seconds
const FIRST = 100, BLOCK = 64; // how many rows come with a list, and how many are fetched together later
const names = new Map(Object.entries(Event).map(([name, type]) => [type, name.toLowerCase()]));
const bitmap = (picture) => picture instanceof ImageData ? createImageBitmap(picture) : picture; // from WebKit: see drawn in worker.js
const camel = (name) => name.replace(/_(.)/g, (_, c) => c.toUpperCase());

export class SottoError extends Error { constructor(problem) { super('sotto: ' + Object.keys(Problem).find((name) => Problem[name] === problem)); this.problem = problem; } }

// The items of a list never change: request a new one when an event says that lists have changed. Rows are fetched in blocks when they are first accessed.
export class List {
  constructor(sotto, { kind, ids, kinds, rows }) { Object.assign(this, { sotto, kind, ids, kinds, count: ids.length, rows, coming: new Map(), onrows: null }); }
  // Returns the row, or undefined while it is being fetched. onrows is called when it has arrived.
  row(i) {
    if (this.rows[i] === undefined && i < this.count) this.load(i, i + 1).catch(() => {});
    return this.rows[i];
  }
  async load(from, to) { // resolves when all of these rows have arrived
    const parts = [];
    for (let at = from - from % BLOCK; at < Math.min(to, this.count); at += BLOCK) {
      const end = Math.min(at + BLOCK, this.count);
      if (this.rows[Math.max(at, from)] !== undefined && this.rows[end - 1] !== undefined) continue;
      if (!this.coming.has(at)) this.coming.set(at, this.sotto.ask('rows', this.kind, this.ids.slice(at, end), this.kinds?.slice(at, end)).then((rows) => {
        rows.forEach((row, i) => { this.rows[at + i] = row; });
        this.onrows?.(at, end);
      }).finally(() => this.coming.delete(at)));
      parts.push(this.coming.get(at));
    }
    await Promise.all(parts);
  }
}

export class Sotto {
  // Rejects with a SottoError: IN_USE when another tab has the library open, NOT_ALLOWED when the browser gives this page no storage.
  static async open({
    program = new URL('../../zig-out/wasm32/sotto.wasm', import.meta.url), ffmpeg = new URL('../../zig-out/wasm32/aeffmpeg.wasm', import.meta.url),
    layout = new URL('../../include/sotto.wasm32.json', import.meta.url), folder = 'sotto', device = 'Browser', cacheBytes = 0, pictureMemory = 0, sound = {},
  } = {}) {
    const sotto = new Sotto(folder, sound);
    try {
      Object.assign(sotto, await sotto.ask('open', { program: String(program), ffmpeg: String(ffmpeg), layout: String(layout), folder, device, cacheBytes, pictureMemory }));
      sotto.persisted = await navigator.storage.persisted().catch(() => false);
      await sotto.openFolders();
    } catch (e) { sotto.end('it was not opened'); throw e; }
    return sotto;
  }

  constructor(folder, sound) {
    Object.assign(this, { waiting: new Map(), asked: 0, listeners: new Map(), folders: [], remembered: new Remembered(folder), output: 'stopped' });
    this.worker = new Worker(new URL('./worker.js', import.meta.url), { type: 'module' });
    this.worker.onmessage = ({ data }) => this.hear(data);
    this.worker.onerror = (e) => this.hear({ crash: e.message || 'the Worker could not be loaded' });
    this.speaker = new SoundPage(this.worker, { ...sound, onstate: (state) => { this.output = state; this.emit('output', state); },
      // By then a block has been rendered with the new shift.
      onshift: () => setTimeout(() => this.ask('sotto_get_player').then((player) => { this.player = player; }, () => {}), 100) });
    this.hidden = () => { if (document.hidden) this.ask('rest').catch(() => {}); };
    document.addEventListener('visibilitychange', this.hidden);
    // The user leaves for another page, and the browser keeps this one in memory for the back button. This page must close its files, because the next page
    // may need them, and Chromium 156 often crashes that page when it has to take them away itself. When the user comes back, the page is reloaded, as in a
    // browser that keeps no pages.
    this.left = (e) => { if (e.persisted) { this.end('the page was left'); addEventListener('pageshow', () => location.reload(), { once: true }); } };
    addEventListener('pagehide', this.left);
    this.leaving = () => { this.ask('rest').catch(() => {}); }; // saves the latest changes before the page goes away
    addEventListener('beforeunload', this.leaving);
  }
  close() { return this.closing ??= this.ask('close').finally(() => this.end('the library was closed')); } // can be called twice
  end(why) {
    removeEventListener('pagehide', this.left);
    removeEventListener('beforeunload', this.leaving);
    document.removeEventListener('visibilitychange', this.hidden);
    this.worker.terminate();
    this.speaker.close();
    this.refuse(why);
  }

  // ---- The Worker ----
  ask(call, ...args) {
    if (this.over) return Promise.reject(new Error(this.over));
    return new Promise((done, failed) => { this.waiting.set(++this.asked, { done, failed }); this.worker.postMessage({ id: this.asked, call, args }); });
  }
  // The same, for an answer that may no longer be needed when it arrives. The signal of an AbortController withdraws the request.
  async askUntil(signal, call, ...args) {
    signal?.throwIfAborted();
    const answer = this.ask(call, ...args), id = this.asked;
    if (!signal || this.over) return answer;
    const stop = () => { const { failed } = this.waiting.get(id) ?? {}; if (this.waiting.delete(id)) { this.worker.postMessage({ forget: id }); failed(signal.reason); } };
    signal.addEventListener('abort', stop);
    try { return await answer; } finally { signal.removeEventListener('abort', stop); }
  }
  refuse(why) { // rejects all open requests, and all later ones
    this.over ??= why;
    for (const { failed } of this.waiting.values()) failed(new Error(why));
    this.waiting.clear();
  }
  hear({ id, result, problem, error, events, state, crash }) {
    Object.assign(this, state); // no event reports that signing in has started, so that state comes with the answer
    if (id) {
      const { done, failed } = this.waiting.get(id) ?? {};
      if (!this.waiting.delete(id)) { // it was withdrawn, or already rejected after a crash
        for (const picture of [result, result?.backdrop]) if (picture instanceof ImageBitmap) picture.close();
        return;
      }
      if (problem === undefined) done(result); else failed(problem ? new SottoError(problem) : new Error(error));
    } else if (events) {
      for (const e of events) this.emit(names.get(e.type), e);
    } else if (crash) {
      this.crash = crash;
      this.refuse(crash);
      this.emit('crash', crash);
    }
  }
  // type: the name of an Event in lower case, or 'output' (the sound is blocked, running or stopped), 'folders', 'persisted' or 'crash'. Returns a function
  // that removes the listener.
  on(type, f) {
    if (!this.listeners.has(type)) this.listeners.set(type, new Set());
    this.listeners.get(type).add(f);
    return () => this.listeners.get(type).delete(f);
  }
  emit(type, what) { // an error in one listener does not stop the others
    this.listeners.get(type)?.forEach((f) => { try { f(what); } catch (e) { reportError(e); } });
  }

  // ---- Persistent storage ----
  // Asks the browser never to delete the library when the disk is nearly full, as it may do with the data of any page. Firefox asks the user, other browsers
  // decide on their own.
  persist() { // only one request at a time, because the user may not answer for a long time
    return this.asking ??= navigator.storage.persist().catch(() => false).then((yes) => {
      Object.assign(this, { asking: null, persisted: yes });
      this.emit('persisted', yes);
      return yes;
    });
  }
  scan(thorough = false) { return this.ask('sotto_scan', thorough); }
  signIn(...args) { if (!this.persisted) this.persist(); return this.ask('sotto_sign_in', ...args); }

  // ---- Folders ----
  async openFolders() {
    const kept = await this.remembered.all();
    this.inLibrary = await this.ask('folders');
    this.folders = [...kept.map(({ name, handle }) => ({ name, handle, state: 'waits' })),
      ...this.inLibrary.filter((name) => !kept.some((f) => f.name === name)).map((name) => ({ name, state: 'choose' }))];
    await Promise.all(this.folders.map((f) => this.allowFolder(f.name, false)));
  }
  // Asks the browser again for a folder that it has remembered. Call it from a click.
  async allowFolder(name, ask = true) {
    const folder = this.folders.find((f) => f.name === name);
    // A remembered folder is not in the library when the browser was closed before the library had saved it. The state of the folder reports how this ends.
    if (folder?.handle && await this.remembered.allowed(folder, ask)) this.mount(folder, !this.inLibrary.includes(name)).catch(() => {});
  }
  async mount(folder, add) {
    const say = (state) => { folder.state = state; this.emit('folders', this.folders); }, { name, handle, files } = folder;
    delete folder.files;
    say('reads');
    try {
      if (files) for (let at = 0; !at || at < files.length; at += PART) {
        await this.ask('bring', name, files.slice(at, at + PART), at === 0);
        files.fill(null, at, at + PART); // the page would otherwise keep all of them until the last one was sent
        if (!this.folders.includes(folder)) return; // removed or replaced in the meantime
      }
      await this.ask('mount', { name, handle }, add);
      say('ready');
    } catch (e) { say('missing'); throw e; }
  }
  // folder: from pick(), dropped() or fromList(). It replaces a folder of the same name.
  async addFolder(folder) {
    if (!this.persisted) this.persist(); // from now on there is data that must not be lost
    this.folders = [...this.folders.filter((f) => f.name !== folder.name), folder];
    await this.mount(folder, true);
    if (this.folders.includes(folder)) await this.remembered.add(folder);
  }
  async removeFolder(name) {
    this.folders = this.folders.filter((f) => f.name !== name);
    await this.remembered.remove(name);
    await this.ask('unmount', name);
    this.emit('folders', this.folders);
  }

  // ---- Lists ----
  async listOf(name, args, first = FIRST) { return new List(this, await this.ask('list', 'sotto_' + name, args, first)); }
  list(what, { of = Kind.EVERYTHING, id = 0, sort = Sort.OWN, filter = 0, find = '', first } = {}) { return this.listOf('get_list', [what, of, id, sort, filter, find], first); }
  mostPlayed(artist, limit = 50) { return this.listOf('most_played', [artist, limit]); }
  similar(kind, id, limit = 20) { return this.listOf('similar', [kind, id, limit]); }
  recentSearches() { return this.listOf('recent_searches', []); }
  pins() { return this.listOf('pins', []); }
  recent(limit = 20) { return this.listOf('recent', [limit]); }
  home(section, limit = 20) { return this.listOf('home', [section, limit]); }
  lengthOf(ids) { return this.ask('lengthOf', Uint32Array.from(ids)); } // a copy, because a part of an array is sent as a whole
  marks(list, sort) { return this.ask('marks', list.kind, list.ids, sort); }
  async search(text, limit = 50, first = 20) {
    const found = await this.ask('search', text, limit, first);
    for (const what of ['tracks', 'albums', 'artists', 'playlists', 'lyrics']) found[what] = new List(this, found[what]);
    return found;
  }
  playTracks(ids, { start = 0, shuffle = false, from = Kind.NOTHING, fromId = 0 } = {}) { return this.ask('playTracks', Uint32Array.from(ids), start, shuffle, from, fromId); }

  seek(position) { return this.ask('sotto_seek', Math.min(Math.max(position, 0), 0xffffffff)); } // clamped, so that the app may jump back past the start

  // ---- Pictures ----
  async cover(id, side, { signal } = {}) { return bitmap(await this.askUntil(signal, 'cover', id, side)); }
  async look(cover, light, { signal } = {}) { const look = await this.askUntil(signal, 'look', cover, light); return look && { ...look, backdrop: await bitmap(look.backdrop) }; }

  // The playing position now, in ms. It needs no call to the Worker.
  position() {
    const { playing, waiting, position, at, length } = this.player;
    const now = playing && !waiting && this.output === 'running' ? position + Math.max(0, this.speaker.now() - at) : position;
    return length ? Math.min(now, length) : now;
  }
}

// Functions that worker.js implements itself.
for (const name of ['rows', 'highlight', 'queue', 'setSound', 'equaliser', 'setEqualiser', 'homeOrder', 'setHomeOrder', 'lyrics']) Sotto.prototype[name] = function (...args) { return this.ask(name, ...args); };
// Functions of sotto.h that need no special handling.
for (const name of ['use_files', 'use_server', 'get_known', 'cancel_sign_in', 'sign_out', 'track_path', 'remember_search', 'forget_search', 'undo', 'like', 'new_playlist',
  'rename_playlist', 'delete_playlist', 'playlist_add', 'playlist_remove', 'playlist_move', 'pin', 'move_pin', 'download', 'get_download', 'get_note', 'set_note', 'play', 'play_next', 'play_last',
  'set_playing', 'next', 'previous', 'set_repeat', 'set_shuffle', 'queue_go', 'queue_remove', 'queue_move', 'queue_clear', 'set_volume', 'set_muted', 'set_metered', 'get_path', 'set_dsd', 'get_dsd'])
  Sotto.prototype[camel(name.replace(/^get_(download)$/, '$1_state').replace(/^get_/, ''))] = function (...args) { return this.ask('sotto_' + name, ...args); };

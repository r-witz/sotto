// The library in its Worker. This loads it, runs it in small steps, answers the requests of the page (sotto.js) and reports events to it.
import { load } from './load.js';
import { Output } from './output.js';
import { openDisk } from './disk.js';
import { Broken, Files } from './files.js';
import { Http, Secrets } from './http.js';
import { Native } from './native.js';

const BUDGET = 8, RATE = 48000, CHANNELS = 2, ROOM = 65536;
const FADE = 1000; // ms that the output keeps running after a pause, for samples on their way and the end of the fade
const PART = 1000; // files that are opened and joined together
const MARKS = 512; // the most marks for a scroll bar
const HOME = 4; // the number of sections that can be ordered on the home page. The fifth is only shown until something has been played
const ANY = 0xffffffff;
const BAD_ARGUMENT = -1, NO_MEMORY = -2, NOT_FOUND = -4, NOT_ALLOWED = -5, NOT_SUPPORTED = -12;

let native, x, V, s = 0, out, disk, files, http, output;
const sound = new Promise((done) => addEventListener('message', ({ data }) => data.sound && done(data.sound)));

class Problem extends Error { constructor(problem) { super('problem ' + problem); this.problem = problem; } }
const check = (r) => { if (r < 0) throw new Problem(r); return r; };

// ---- Opening and closing ----
function hostOf(memory) { // the JavaScript functions that src/sotto_web.c imports
  let secrets;
  const secret = (f) => { try { return f(secrets ??= new Secrets(disk)); } catch (e) { if (e.name !== 'QuotaExceededError') throw new Broken(String(e)); console.warn('a token could not be saved', e); } };
  files = new Files(memory);
  http = new Http(soon, crashed);
  return { wasi_snapshot_preview1: files.functions(), sotto: {
    wake: () => soon(),
    http: (id, method, url, headers, body, size, background) =>
      http.start(id, native.peek(method), native.peek(url), native.peekPairs(headers), size ? native.bytes.slice(body, body + size) : undefined, background),
    http_cancel: (id) => http.cancel(id),
    http_now: (url, headers, to, size) => {
      const got = http.now(native.peek(url), native.peekPairs(headers));
      if (typeof got === 'number') return BigInt(got);
      native.bytes.set(got.subarray(0, size), to);
      return BigInt(Math.min(got.length, size));
    },
    secret_get: (key, to, size) => {
      const value = secret((all) => all.get(native.peek(key)));
      if (value === undefined) return -1;
      const bytes = new TextEncoder().encode(value);
      native.bytes.set(bytes.subarray(0, size), to);
      return bytes.length;
    },
    secret_set: (key, value) => secret((all) => all.set(native.peek(key), native.peek(value))),
  } };
}
async function open({ program, ffmpeg, layout, folder, device, cacheBytes, pictureMemory }) {
  const [module, table, opened] = await Promise.all([load({ program, ffmpeg, imports: hostOf }), fetch(layout).then((r) => r.json()), openDisk(folder)]);
  disk = opened;
  files.use(disk);
  native = new Native(module, table);
  http.connect(native, () => s);
  x = module.exports;
  V = table.values;
  if (x.sotto_layout?.() >>> 0 !== V.SOTTO_LAYOUT) throw new Error('sotto.wasm was built from another sotto.h than sotto.wasm32.json. Build it again: zig build wasm');
  if (!(out = x.malloc(ROOM))) throw new Problem(NO_MEMORY);
  // Called directly, because it is not part of sotto.h and so not in the table.
  check(x.sotto_web_open(native.put('/data/keep'), native.put('/data/cache'), native.put(device), BigInt(cacheBytes), BigInt(pictureMemory), out));
  s = native.view.getUint32(out, true);
  native.done();
  output = new Output(await sound, module, 'sotto_web_render', s, soon);
  soon();
  return { ...state(...Object.keys(STATES)), isolated: self.crossOriginIsolated };
}
function close() {
  if (!s) return;
  const was = s;
  output.halt();
  s = 0;
  x.sotto_close(was);
  disk.end();
}

// ---- Steps ----
const again = new MessageChannel();
let planned = false, timer = 0, playing = false, quiet = 0;
again.port1.onmessage = step;
function soon() { if (s && !planned) { planned = true; again.port2.postMessage(0); } }
function step() {
  planned = false;
  if (!s) return;
  clearTimeout(timer);
  try {
    native.done(); // frees the arguments of earlier calls
    const wait = x.sotto_pump(s, BUDGET), news = tell();
    if (news || wait) askAgain();
    try { disk.save(false); } catch (e) { if (e.name !== 'QuotaExceededError') throw e; } // a full disk is reported to the library when it syncs a file
    play(wait);
    if (wait === 0) soon(); else if (wait > 0) timer = setTimeout(soon, wait);
  } catch (e) { crashed(e); }
}
function crashed(e) { s = 0; output?.halt(); postMessage({ crash: String(e?.stack ?? e) }); }

const STATES = { source: 'sotto_source', player: 'sotto_player', scanState: 'sotto_scan_state', signInState: 'sotto_sign_in_state', sound: 'sotto_sound' };
const getter = (struct) => 'sotto_get_' + struct.slice(6).replace('_state', '');
function state(...names) {
  const all = {};
  for (const name of names) { x[getter(STATES[name])](s, out); all[name] = native.struct(STATES[name], out); }
  return all;
}
function tell() { // posts all events together with the state they changed, so that the page need not request it
  const events = [], about = new Set();
  let news = false;
  while (x.sotto_next_event(s, out)) {
    const e = native.struct('sotto_event', out), { type } = e;
    events.push(e);
    if (type === V.SOTTO_EVENT_SOURCE) { native.forget(); for (const name in STATES) about.add(name); }
    if (type === V.SOTTO_EVENT_PLAYER || type === V.SOTTO_EVENT_TRACK) about.add('player').add('sound');
    if (type === V.SOTTO_EVENT_SCAN) about.add('scanState').add('source'); // source: whether the server can be reached
    if (type === V.SOTTO_EVENT_SIGN_IN) about.add('signInState').add('source');
    news ||= type === V.SOTTO_EVENT_PICTURE || type === V.SOTTO_EVENT_LYRICS;
  }
  if (events.length) postMessage({ events, state: state(...about) });
  return news;
}
function play(wait) {
  x.sotto_get_player(s, out);
  const wanted = native.view.getInt32(out, true) !== 0; // the first field of sotto_player: playing
  if (wanted) { clearTimeout(quiet); quiet = 0; }
  if (wanted && !playing) {
    playing = true;
    (output.opening ??= output.open(RATE, CHANNELS)).then(() => { if (playing) output.start(); });
  }
  if (!wanted && playing && !quiet) quiet = setTimeout(() => { quiet = 0; playing = false; output.stop(); }, FADE);
  if (playing && wait) output.wake(wait / 1000); // the audio thread calls back when it needs more, because timers may be throttled while the page is hidden
}

// ---- Requests of the page ----
const OUT = { ...Object.fromEntries(Object.values(STATES).map((struct) => [getter(struct), struct])),
  sotto_get_known: 'sotto_source', sotto_get_download: 'sotto_download_state', sotto_get_output: 'sotto_output', sotto_get_path: 'sotto_path' };
const LISTS = new Set(['get_list', 'most_played', 'similar', 'recent_searches', 'pins', 'recent', 'home'].map((name) => 'sotto_' + name));
const waiting = new Set(); // requests whose answer is not ready yet
let asked = 0; // the id of the request that is being handled

// Checks the types of arguments from the page. C would take a number in place of a string for an address.
function fit(name, args) {
  const { takes } = native.layout.calls[name];
  if (args.some((a, i) => typeof a !== (takes[i + 1] === 'text' ? 'string' : typeof a === 'boolean' ? 'boolean' : 'number') || Number.isNaN(a))) throw new Problem(BAD_ARGUMENT);
  return args;
}
const sized = (array, size) => { if (array?.length !== size) throw new Problem(BAD_ARGUMENT); return array; };

// Calls any function of sotto.h that takes the library, numbers and strings. Returns the struct that it fills, or its result. A problem is thrown.
function plain(name, args) {
  const { takes, gives } = native.layout.calls[name], struct = OUT[name];
  if (args.length !== takes.length - (struct ? 2 : 1)) throw new Problem(BAD_ARGUMENT);
  const r = native.call(name, s, ...fit(name, args), ...(struct ? [out] : []));
  if (gives === 'i32') check(r);
  if (name === 'sotto_get_known' && !r) return null;
  return struct ? native.struct(struct, out) : gives === 'void' ? undefined : r;
}
const list = ({ kind, count, ids, kinds }, first) => {
  const all = { kind, count, ids: native.numbers(ids, count), kinds: kinds ? native.bytes.slice(kinds, kinds + count) : null };
  return { ...all, rows: rows(kind, all.ids.subarray(0, first), all.kinds?.subarray(0, first)) };
};
function rows(kind, ids, kinds) {
  const [name, struct] = {
    [V.SOTTO_TRACK]: ['sotto_get_tracks', 'sotto_track'], [V.SOTTO_ALBUM]: ['sotto_get_albums', 'sotto_album'], [V.SOTTO_ARTIST]: ['sotto_get_artists', 'sotto_artist'],
    [V.SOTTO_PLAYLIST]: ['sotto_get_playlists', 'sotto_playlist'], [V.SOTTO_MIXED]: ['sotto_get_rows', 'sotto_row'],
  }[kind] ?? ['sotto_get_tiles', 'sotto_tile'];
  if (!ids.length) return [];
  const to = native.take(ids.length * native.shape(struct).size);
  native.call(name, s, ...(kind === V.SOTTO_MIXED ? [kinds] : struct === 'sotto_tile' ? [kind] : []), ids, ids.length, to);
  return native.rows(struct, to, ids.length);
}
function later(ask) { // ask() returns undefined while the answer is not ready
  const answer = ask(), id = asked;
  return answer !== undefined ? answer : new Promise((done, failed) => waiting.add({ id, ask, done, failed }));
}
function forget(id) { for (const w of waiting) if (w.id === id) waiting.delete(w); } // the page has withdrawn the request and expects no answer
function askAgain() { // the library drops the oldest requests, and asking again renews them
  for (const w of waiting) try { const answer = w.ask(); if (answer !== undefined) { waiting.delete(w); w.done(answer); } } catch (e) { waiting.delete(w); w.failed(e); }
}
const pixels = (at, width, height) => new ImageData(new Uint8ClampedArray(native.bytes.slice(at, at + width * height * 4).buffer), width, height);

const calls = {
  open, close,
  rest() { x.sotto_rest(s); },
  list: (name, args, first) => {
    if (!LISTS.has(name)) throw new TypeError(name);
    const at = native.call(name, s, ...fit(name, args));
    if (!at) throw new Problem(NO_MEMORY);
    const all = list(native.struct('sotto_list', at), first);
    x.sotto_free_list(at);
    return all;
  },
  lengthOf: (ids) => Number(native.call('sotto_length_of', s, ids, ids.length)),
  marks(kind, ids, sort) {
    const to = native.take(MARKS * 8), n = native.call('sotto_get_marks', s, kind, ids, ids.length, sort, to, MARKS);
    return native.rows('sotto_mark', to, n);
  },
  rows: (kind, ids, kinds) => rows(kind, Uint32Array.from(ids), kind === V.SOTTO_MIXED ? sized(Uint8Array.from(kinds), ids.length) : null),
  search(text, limit, first) {
    const at = native.call('sotto_search', s, String(text), limit);
    if (!at) throw new Problem(NO_MEMORY);
    const r = native.struct('sotto_results', at), all = { best: r.bestKind ? rows(V.SOTTO_MIXED, new Uint32Array([r.best]), new Uint8Array([r.bestKind]))[0] : null };
    for (const what of ['tracks', 'albums', 'artists', 'playlists', 'lyrics']) all[what] = list(r[what], first);
    const { count } = r.lyrics, times = native.numbers(r.times, count), texts = native.numbers(r.texts, count);
    all.lines = Array.from(native.numbers(r.lines, count), (index, i) => ({ index, text: native.peek(texts[i]), time: times[i] === ANY ? null : times[i] }));
    all.matches = native.numbers(r.matches, r.playlists.count);
    x.sotto_free_results(at);
    return all;
  },
  highlight(text, query) { // the library counts in bytes, a page in characters
    [text, query] = [String(text), String(query)];
    const n = native.call('sotto_highlight', text, query, out, 64), bytes = new TextEncoder().encode(text), length = (from, size) => new TextDecoder().decode(bytes.subarray(from, from + size)).length;
    return Array.from(native.numbers(out, n * 2)).map((v, i, all) => (i % 2 ? length(all[i - 1], v) : length(0, v)));
  },
  queue() {
    const at = x.sotto_get_queue(s);
    if (!at) throw new Problem(NO_MEMORY);
    const q = native.struct('sotto_queue', at), all = { current: q.current, tracks: native.numbers(q.tracks, q.count), entries: native.numbers(q.entries, q.count) };
    x.sotto_free_queue(at);
    return all;
  },
  playTracks: (ids, ...args) => void check(native.call('sotto_play_tracks', s, ids, ids.length, ...args)),
  setSound(changes) {
    const { fields } = native.layout.structs.sotto_sound, all = { ...state('sound').sound, ...changes };
    for (const name in fields) native.view.setInt32(out + fields[name][1], all[name.replace(/_(.)/g, (_, c) => c.toUpperCase())], true);
    x.sotto_set_sound(s, out);
    return state('sound').sound;
  },
  equaliser() { x.sotto_get_equaliser(s, out); return Array.from(new Float32Array(native.memory.buffer, out, V.SOTTO_EQ_BANDS)); },
  homeOrder() { x.sotto_get_home_order(s, out, out + 4); return Array.from({ length: HOME }, (_, i) => ({ section: native.bytes[out + i], shown: native.bytes[out + 4 + i] !== 0 })); },
  setEqualiser(db) { native.call('sotto_set_equaliser', s, sized(Float32Array.from(db), V.SOTTO_EQ_BANDS)); },
  setHomeOrder(order) {
    sized(order, HOME);
    native.call('sotto_set_home_order', s, new Uint8Array(order.map((o) => o.section)), new Uint8Array(order.map((o) => o.shown)));
  },
  cover: (id, side) => later(() => {
    const r = x.sotto_get_cover(s, id, side, out);
    if (r === V.SOTTO_WAIT) return undefined;
    if (r < 0) return null;
    const { width, height, rgba } = native.struct('sotto_picture', out), picture = pixels(rgba, width, height);
    x.sotto_free_picture(out);
    return picture;
  }),
  look: (cover, light) => later(() => {
    const r = x.sotto_get_look(s, cover, light, out);
    if (r === V.SOTTO_WAIT) return undefined;
    if (r < 0) return null;
    const at = (field) => out + native.layout.structs.sotto_look.fields[field][1], v = native.view, side = V.SOTTO_BACKDROP_SIDE;
    const look = { opacity: v.getFloat32(at('opacity'), true) };
    for (const [name, field] of [['fill', 'fill'], ['line', 'line'], ['text', 'text'], ['onFill', 'on_fill']]) look[name] = v.getUint32(at(field), true);
    return { ...look, backdrop: pixels(at('backdrop'), side, side) };
  }),
  lyrics: (track) => later(() => {
    const r = x.sotto_get_lyrics(s, track, out);
    if (r === V.SOTTO_WAIT) return undefined;
    if (r < 0) return null;
    const { count, timed, times, lines } = native.struct('sotto_lyrics', out);
    return { times: timed ? native.numbers(times, count) : null, lines: Array.from(native.numbers(lines, count), (at) => native.text(at)) };
  }),
  // A picked folder comes as files, which the page sends in parts with bring(), or as a handle, which mount() walks through. The library is told to wait
  // until that is finished.
  bring(name, part, first) {
    if (first) files.mount(name);
    files.add(name, part);
  },
  async mount({ name, handle }, add) {
    if (handle) {
      const top = files.mount(name), here = () => s && files.has(name, top); // false when it was removed or replaced in the meantime
      try { await walk(handle, (part) => { if (here()) files.add(name, part); return here(); }); } catch (e) { // it is gone or may no longer be read. Unmounting it ends the waiting
        if (here()) { files.unmount(name); x.sotto_scan(s, 0); soon(); }
        throw e;
      }
      if (!here()) return;
    }
    files.ready(name);
    if (add) { check(x.sotto_use_files(s)); check(native.call('sotto_add_folder', s, '/music/' + name)); }
    x.sotto_scan(s, 0);
  },
  folders: () => Array.from({ length: x.sotto_folder_count(s) }, (_, i) => native.peek(x.sotto_folder(s, i)).slice('/music/'.length)),
  // Not found when it was still being read in.
  unmount(name) { files.unmount(name); const r = native.call('sotto_remove_folder', s, '/music/' + name); if (r !== NOT_FOUND) check(r); },
};
// Calls take() with [path, File] pairs, about a thousand at a time, for everything in the folder, until it returns false. Handles and Files are not kept,
// because each costs the browser several KB.
async function walk(top, take) {
  const folders = [[top, '']];
  let found = [];
  const open = async () => { // 32 files at once, as each waits for another process
    const files = found;
    let next = 0;
    found = [];
    // Null when the file has disappeared.
    await Promise.all(Array.from({ length: 32 }, async () => { while (next < files.length) { const i = next++, [handle, path] = files[i]; files[i] = await handle.getFile().then((file) => [path, file], () => null); } }));
    return take(files.filter((f) => f));
  };
  for (const [folder, path] of folders) for await (const [name, handle] of folder.entries()) {
    if (handle.kind !== 'file') folders.push([handle, path + name + '/']);
    else if (found.push([handle, path + name]) >= PART && !(await open())) return;
  }
  await open();
}

// Pictures become bitmaps here, because this takes the page too long while hundreds of covers scroll by. Not in WebKit: 27.2 crashes after a Worker has
// created thousands of them, so there the page does it (sotto.js).
const WEBKIT = /AppleWebKit/.test(navigator.userAgent) && !/Chrome/.test(navigator.userAgent);
async function drawn(result) {
  if (WEBKIT) return result;
  if (result instanceof ImageData) return createImageBitmap(result);
  if (result?.backdrop) result.backdrop = await createImageBitmap(result.backdrop);
  return result;
}
addEventListener('message', async ({ data: { id, call, args, forget: over } }) => {
  if (over) forget(over);
  if (!id) return;
  try {
    if (!s && call !== 'open') throw new Problem(NOT_SUPPORTED);
    asked = id;
    const answer = calls[call] ? calls[call](...args) : plain(call, args);
    soon();
    const result = await drawn(await answer);
    // Events go first, so that the page already has the state after this call. The second soon() is for mount, which creates work only after waiting.
    if (s) { if (tell()) askAgain(); soon(); }
    postMessage({ id, result, state: s && /sign_in$/.test(call) ? state('signInState') : undefined }, [result, result?.backdrop].flatMap((v) => v instanceof ImageBitmap ? v : v instanceof ImageData ? v.data.buffer : []));
  } catch (e) {
    if (e instanceof Broken && !s) e.problem = NOT_ALLOWED; // it failed while opening
    else if (e instanceof Broken || e instanceof WebAssembly.RuntimeError) crashed(e);
    postMessage({ id, problem: e.problem ?? 0, error: e.problem ? '' : String(e?.stack ?? e) });
  }
});

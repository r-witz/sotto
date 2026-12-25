// Tests the web build without a browser: sotto.wasm and aeffmpeg.wasm share one memory, as in the Worker of a page, and
// use files of this computer in place of the page's files. Nothing is heard: the samples are compared instead.
// usage: node tests/web.mjs FOLDER_WITH_THE_WASM_FILES WORK_FOLDER    Needs ffmpeg to make the music.
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { WASI } from 'node:wasi';

const [built, work] = process.argv.slice(2).map((p) => path.resolve(p)), here = path.dirname(new URL(import.meta.url).pathname);
const layout = JSON.parse(fs.readFileSync(path.join(here, '../include/sotto.wasm32.json')));
const V = new Proxy(layout.values, { get: (all, name) => { if (!(name in all)) throw new Error('sotto.h has no ' + String(name)); return all[name]; } });
let checks = 0, failures = 0;
const check = (ok, what) => { checks++; if (!ok) { failures++; console.log('FAILED:', what); } };

// ---- Music: two tracks at 48 kHz with a cover beside them, and the samples that ffmpeg decodes from the first ----
const music = path.join(work, 'music/Album'), ffmpeg = (...a) => execFileSync('ffmpeg', ['-v', 'error', '-y', ...a], { maxBuffer: 1 << 28 });
fs.rmSync(work, { recursive: true, force: true });
fs.mkdirSync(music, { recursive: true });
fs.mkdirSync(path.join(work, 'data'));
for (const [n, hz, end] of [[1, 440, 'flac'], [2, 660, 'mp3']])
  ffmpeg('-f', 'lavfi', '-i', `sine=${hz}:r=48000:d=3`, '-ac', '2', '-metadata', `title=Tone ${n}`, '-metadata', 'artist=Maker', '-metadata', 'album=Tones', '-metadata', `track=${n}`, path.join(music, `${n}.${end}`));
ffmpeg('-f', 'lavfi', '-i', 'color=0x3366cc:s=300x300', '-frames:v', '1', path.join(music, 'cover.png'));
const raw = ffmpeg('-i', path.join(music, '1.flac'), '-f', 'f32le', '-'), wanted = new Float32Array(raw.buffer.slice(raw.byteOffset, raw.byteOffset + raw.length));

// ---- The two modules, as bindings/web/load.js joins them ----
const memory = new WebAssembly.Memory({ initial: 256, maximum: 16384, shared: true }), table = new WebAssembly.Table({ initial: 16384, element: 'anyfunc' });
const env = { memory, __indirect_function_table: table };
const start = async (file, more) => {
  const wasi = new WASI({ version: 'preview1', preopens: { '/music': path.join(work, 'music'), '/data': path.join(work, 'data') } });
  const module = await WebAssembly.compile(fs.readFileSync(path.join(built, file)));
  const { exports } = await WebAssembly.instantiate(module, { ...more, wasi_snapshot_preview1: wasi.wasiImport });
  wasi.initialize({ exports: { ...exports, memory } });
  return exports;
};
const view = () => new DataView(memory.buffer), bytes = () => new Uint8Array(memory.buffer);
const text = (at) => { let end = at; while (bytes()[end]) end++; return new TextDecoder().decode(bytes().slice(at, end)); };
const requests = [], secrets = new Map(), pairs = (at) => { const all = []; for (; view().getUint32(at, true); at += 4) all.push(text(view().getUint32(at, true))); return all; };
let woken = 0;
const page = {
  wake: () => { woken++; },
  http: (id, method, url, headers) => { requests.push({ id, method: text(method), url: text(url), headers: pairs(headers) }); },
  http_cancel: () => {}, http_now: () => BigInt(V.SOTTO_NOT_SUPPORTED),
  secret_get: (key, out, size) => {
    const v = secrets.get(text(key));
    if (!v) return -1;
    bytes().set(v.subarray(0, size), out);
    return v.length;
  },
  secret_set: (key, value) => { if (value) secrets.set(text(key), Buffer.from(text(value))); else secrets.delete(text(key)); },
};
const ff = await start('aeffmpeg.wasm', { env }), x = await start('sotto.wasm', { env: { ...ff, ...env }, sotto: page });

// ---- The work of a binding: texts, and structs read with the table of offsets ----
const put = (t) => { const b = Buffer.from(t + '\0'), at = x.malloc(b.length); bytes().set(b, at); return at; };
const read = { u8: (at) => view().getUint8(at), i32: (at) => view().getInt32(at, true), u32: (at) => view().getUint32(at, true), u64: (at) => Number(view().getBigUint64(at, true)), f32: (at) => view().getFloat32(at, true),
  f64: (at) => view().getFloat64(at, true), pointer: (at) => view().getUint32(at, true), text: (at) => { const p = view().getUint32(at, true); return p ? text(p) : null; } };
const struct = (name, at) => Object.fromEntries(Object.entries(layout.structs[name].fields).map(([f, [type, offset, count]]) => [f, count ? at + offset : read[type] ? read[type](at + offset) : struct(type, at + offset)]));
const room = x.malloc(65536), ask = (call, name, ...a) => { const r = x[call](...a, room); return Object.assign(struct(name, room), { r }); };

for (const name of Object.keys(layout.calls)) check(typeof x[name] === 'function', name + ' is not exported');
const open = () => { const r = x.sotto_web_open(put('/data/data'), put('/data/cache'), put('Test'), 0n, room); return r ? 0 : view().getUint32(room, true); };
let s = open();
check(s, 'it does not open');
const events = new Set(), pump = (until, ms = 20000) => {
  for (const end = Date.now() + ms; Date.now() < end;) {
    const next = x.sotto_pump(s, 10);
    while (x.sotto_next_event(s, room)) events.add(view().getInt32(room, true));
    if (until()) return true;
    if (next !== 0) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 2);
  }
  return false;
};
const player = () => ask('sotto_get_player', 'sotto_player', s);

// ---- Local files: scan, rows, a cover, a look ----
check(!x.sotto_use_files(s) && !x.sotto_add_folder(s, put('/music')), 'no folder');
const tracks = () => { const l = x.sotto_get_list(s, V.SOTTO_TRACK, V.SOTTO_EVERYTHING, 0, V.SOTTO_SORT_NAME, 0, put('')), o = struct('sotto_list', l), ids = Array.from({ length: o.count }, (_, i) => view().getUint32(o.ids + 4 * i, true)); x.sotto_free_list(l); return ids; };
check(pump(() => tracks().length === 2 && !ask('sotto_get_scan', 'sotto_scan_state', s).running), 'the scan does not end');
const ids = tracks(), kinds = x.malloc(4), list = x.malloc(16);
bytes().set([V.SOTTO_TRACK, V.SOTTO_TRACK, V.SOTTO_ALBUM], kinds);
new Uint32Array(memory.buffer, list, 3).set([...ids, 1]);
check(x.sotto_get_rows(s, kinds, list, 3, room) === 3, 'rows');
const row = [0, 1, 2].map((i) => struct('sotto_row', room + i * layout.structs.sotto_row.size));
check(row[0].title === 'Tone 1' && row[1].title === 'Tone 2' && row[1].subtitle === 'Maker' && row[2].title === 'Tones' && row[2].count === 2, JSON.stringify(row));
check(pump(() => x.sotto_get_cover(s, row[2].cover, 50, room) === V.SOTTO_READY), 'no cover');
const cover = struct('sotto_picture', room), dot = bytes().slice(cover.rgba, cover.rgba + 4);
check(cover.width === 50 && Math.abs(dot[0] - 0x33) < 4 && Math.abs(dot[1] - 0x66) < 4 && Math.abs(dot[2] - 0xcc) < 4 && dot[3] === 255, 'cover ' + dot);
x.sotto_free_picture(room);
check(pump(() => x.sotto_get_look(s, row[2].cover, 0, room) === V.SOTTO_READY) && struct('sotto_look', room).opacity > 0, 'no look');

// ---- Playing: every sample of the lossless track must be the one in the file, and then the second track follows ----
new Int32Array(memory.buffer, room, 1).set([0]); // same_volume off
x.sotto_get_sound(s, room);
view().setInt32(room + layout.structs.sotto_sound.fields.same_volume[1], 0, true);
x.sotto_set_sound(s, room);
new Uint32Array(memory.buffer, list, 2).set(ids);
check(!x.sotto_play_tracks(s, list, 2, 0, 0, V.SOTTO_NOTHING, 0), 'play');
const N = 128, out = x.malloc(N * 8), heard = [];
let quiet = 0, worst = 0;
check(pump(() => {
  for (let i = 0; i < 40; i++) {
    const n = x.sotto_web_render(s, out, N, 0, 48000);
    if (!n && heard.length) quiet++;
    if (n) heard.push(new Float32Array(memory.buffer.slice(out, out + n * 8)));
    if (heard.length > 1200) return true;
  }
  return player().track === ids[1] && heard.length > 1200;
}), 'it does not play to the second track: ' + JSON.stringify(player()) + ', blocks ' + heard.length);
const all = new Float32Array(heard.reduce((n, h) => n + h.length, 0));
heard.reduce((at, h) => (all.set(h, at), at + h.length), 0);
for (let i = 0; i < wanted.length && i < all.length; i++) worst = Math.max(worst, Math.abs(wanted[i] - all[i]));
check(all.length > wanted.length + 1000 && worst < 1e-6, `${all.length} samples, of ${wanted.length}; the worst is wrong by ${worst}`);
check(all.subarray(wanted.length, wanted.length + 20000).some((v) => Math.abs(v) > 0.05), 'the second track is silent');
check(pump(() => player().track === ids[1]), 'the player does not say that the second track plays');

// ---- A server: requests go to the page, and a wrong password is reported ----
check(!x.sotto_sign_in(s, V.SOTTO_SOURCE_NAVIDROME, put('https://music.invalid'), put('me'), put('a wrong one')), 'sign in');
check(pump(() => requests.length), 'no request');
check(requests[0]?.url.startsWith('https://music.invalid/rest/') && !requests[0].url.includes('wrong'), requests[0]?.url);
const answer = put('{"subsonic-response":{"status":"failed","version":"1.16.1","error":{"code":40,"message":"Wrong"}}}');
for (let i = 0; i < requests.length; i++) { x.sotto_http_head(s, requests[i].id, 200, 0); x.sotto_http_body(s, requests[i].id, answer, text(answer).length); x.sotto_http_done(s, requests[i].id, 0); pump(() => false, 50); }
check(pump(() => !ask('sotto_get_sign_in', 'sotto_sign_in_state', s).running), 'the sign-in does not end');
check(ask('sotto_get_sign_in', 'sotto_sign_in_state', s).problem === V.SOTTO_SIGN_IN, 'problem ' + struct('sotto_sign_in_state', room).problem);

// ---- After a restart everything is there again ----
x.sotto_like(s, V.SOTTO_TRACK, ids[1], 1);
x.sotto_close(s);
s = open();
check(s && pump(() => tracks().length === 2, 5000) && x.sotto_get_tracks(s, list + 4, 1, room) === 1 && struct('sotto_track', room).liked === 1 && player().track === ids[1], 'after opening it again');
check(woken > 0 && events.has(V.SOTTO_EVENT_LIBRARY) && events.has(V.SOTTO_EVENT_PICTURE) && events.has(V.SOTTO_EVENT_TRACK), 'events ' + [...events]);
x.sotto_close(s);
console.log(`web: ${checks} checks, ${failures} failures, ${(memory.buffer.byteLength / 1048576).toFixed(0)} MB of memory`);
process.exit(failures ? 1 : 0);

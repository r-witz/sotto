// The functions of the test page, called by run.mjs.
import * as api from '../sotto.js';

Object.assign(globalThis, api, { api, events: [], blocks: [], taps: 0 });
// Everything that goes to the speakers also goes through the tap, which sends it here.
async function onopen(context, node) {
  await context.audioWorklet.addModule('./tap.js');
  const tap = new AudioWorkletNode(context, 'tap', { numberOfOutputs: 0 });
  tap.port.onmessage = ({ data }) => blocks.push(data);
  node.connect(tap);
  taps++;
}
globalThis.start = async (options) => {
  const t = performance.now();
  globalThis.sotto = await api.Sotto.open({ program: '/built/sotto.wasm', ffmpeg: '/built/aeffmpeg.wasm', sound: { onopen }, ...options });
  for (const type of Object.keys(api.Event)) sotto.on(type.toLowerCase(), (e) => events.push([type, e.id, e.problem]));
  sotto.on('crash', (e) => console.error('crash', e));
  return performance.now() - t;
};
// Opens the library with local files as the source, because playlists need a source.
globalThis.files = async () => { if (!sotto.source.type) await sotto.useFiles(); await until(() => sotto.source.type === api.Source.LOCAL); };
globalThis.own = async () => { const t = await start(); await files(); return t; };
globalThis.sleep = (ms) => new Promise((done) => setTimeout(done, ms));
globalThis.until = async (test, ms = 60000) => { for (const end = performance.now() + ms; !(await test()); await sleep(5)) if (performance.now() > end) throw new Error('took too long: ' + test); };
globalThis.problemOf = (promise) => promise.then(() => 0, (e) => e.problem ?? String(e));
// The state of an open library, printed when a test fails.
globalThis.everything = async () => ({
  queue: (await sotto.queue()).tracks.length, track: sotto.player.track, at: sotto.position(), tracks: (await sotto.list(Kind.TRACK)).count, playlists: (await sotto.list(Kind.PLAYLIST)).count,
  folders: sotto.folders.map(({ name, state }) => ({ name, state })), known: await sotto.ask('folders'), source: sotto.source, scan: sotto.scanState,
});
globalThis.chosen = () => api.fromList(document.querySelector('input').files);
globalThis.scanned = async () => { await until(() => sotto.scanState.done || events.some(([type]) => type === 'SCAN')); await until(() => !sotto.scanState.running, 600000); return sotto.scanState; };
// Finds which part of `want` was heard, sample for sample. Leading silence does not count. Both are interleaved.
globalThis.same = (want) => {
  const got = new Float32Array(blocks.reduce((n, b) => n + b[0].length * 2, 0));
  let at = 0;
  for (const [left, right] of blocks) for (let i = 0; i < left.length; i++) { got[at++] = left[i]; got[at++] = right[i]; }
  const first = (x) => { const i = x.findIndex((v) => v !== 0); return i < 0 ? x.length : i - i % 2; }, a = first(got), b = first(want);
  let worst = 0, n = 0;
  for (; a + n < got.length && b + n < want.length; n++) worst = Math.max(worst, Math.abs(got[a + n] - want[b + n]));
  return { frames: n / 2, of: (want.length - b) / 2, worst, after: got.subarray(a + n).reduce((m, v) => Math.max(m, Math.abs(v)), 0) };
};
globalThis.loaded = true;

// The functions of the test page, called by run.mjs and hidden.mjs.
import { SoundPage } from '../../page.js';

const worker = new Worker(new URL('./worker.js', import.meta.url), { type: 'module' });
let call = 0;
const waiting = new Map();
worker.onmessage = ({ data }) => { const { yes, no } = waiting.get(data.call); waiting.delete(data.call); data.error ? no(new Error(data.error)) : yes(data.result); };
worker.onerror = (e) => console.error('worker', e.message, e.filename, e.lineno);
globalThis.ask = (what, ...args) => new Promise((yes, no) => { waiting.set(++call, { yes, no }); worker.postMessage({ call, what, args }); });

globalThis.takes = []; // one for each AudioContext: { rate, channels, blocks }
async function onopen(context, node) {
  const take = { rate: context.sampleRate, channels: node.channelCount, blocks: [] };
  await context.audioWorklet.addModule('./tap.js');
  const tap = new AudioWorkletNode(context, 'tap', { numberOfOutputs: 0 });
  tap.port.onmessage = ({ data }) => take.blocks.push({ data: data.slice(1), at: performance.now() });
  node.connect(tap);
  takes.push(take);
}
globalThis.states = [];
globalThis.sound = new SoundPage(worker, { onopen, onstate: (s) => states.push([s, performance.now()]) });
globalThis.ready = ask('ready');

globalThis.sleep = (ms) => new Promise((done) => setTimeout(done, ms));
globalThis.busy = (ms) => { for (const end = performance.now() + ms; performance.now() < end;); };
globalThis.until = async (test, ms = 20000) => { for (const end = performance.now() + ms; !(await test()); await sleep(20)) if (performance.now() > end) throw new Error('took too long: ' + test); };
globalThis.native = async (name) => new Float32Array(await (await fetch('/work/native/' + name + '.f32')).arrayBuffer());
// All samples that one context played, interleaved.
globalThis.joined = ({ channels, blocks }) => {
  const n = blocks[0]?.data[0].length ?? 0, x = new Float32Array(blocks.length * n * channels);
  blocks.forEach(({ data }, b) => { for (let c = 0; c < channels; c++) for (let i = 0; i < n; i++) x[(b * n + i) * channels + c] = data[c][i]; });
  return x;
};
// Compares what was played with the expected samples, without leading silence. The result has the number of frames compared, the largest difference and the
// loudest sample after the end.
globalThis.same = (got, want, channels) => {
  const first = (x) => { const i = x.findIndex((v) => v !== 0); return i < 0 ? 0 : i - (i % channels); };
  const a = first(got), b = first(want), n = Math.min(got.length - a, want.length - b);
  let worst = 0, after = 0;
  for (let i = 0; i < n; i++) worst = Math.max(worst, Math.abs(got[a + i] - want[b + i]));
  for (let i = a + n; i < got.length; i++) after = Math.max(after, Math.abs(got[i]));
  return { frames: n / channels, of: (want.length - b) / channels, worst, after };
};

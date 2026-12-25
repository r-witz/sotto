// The Worker of the test page: loads ae.wasm, decodes files and plays them. A complete example for ../../SOUND.md.
import { now } from '../../clock.js';
import { load } from '../../load.js';
import { Player } from './player.js';

const files = [];
let player, program;
const sound = new Promise((done) => { self.addEventListener('message', ({ data }) => { if (data.sound) done(data.sound); }); });
const started = (async () => {
  const port = await sound;
  program = await load({
    program: '/work/ae.wasm', ffmpeg: '/ffmpeg/aeffmpeg.wasm',
    imports: (memory) => ({ ae: {
      read(file, at, out, n) { const part = files[file].subarray(at, at + n); new Uint8Array(memory.buffer).set(part, out); return part.length; },
      close(file) { files[file] = null; },
    } }),
  });
  return port;
})();
async function open(name) {
  const bytes = new Uint8Array(await (await fetch('/work/files/' + name)).arrayBuffer()), x = program.exports;
  const s = x.source_open(files.push(bytes) - 1, bytes.length);
  if (!s) throw new Error(name + ': error ' + new Float64Array(program.memory.buffer, x.numbers(), 1)[0]);
  return s;
}
const calls = {
  async ready() { const port = await started; player = new Player(port, program); return self.crossOriginIsolated; },
  again(options) { player = new Player(player.output.port, program, options); },
  // Decodes a whole file and compares it with the samples of the native library.
  async decode(name) {
    const want = new Float32Array(await (await fetch('/work/native/' + name + '.f32')).arrayBuffer());
    const t = performance.now(), x = program.exports, s = await open(name), numbers = new Float64Array(program.memory.buffer, x.numbers(), 4);
    x.source_info(s);
    const [rate, channels, , lossless] = numbers, out = x.malloc(4096 * channels * 4);
    let at = 0, worst = 0, other = 0, time = 0, last;
    for (;;) {
      const t0 = performance.now(), n = x.source_read(s, out, 4096, 4);
      time += performance.now() - t0;
      if (n < 0) throw new Error(name + ': error ' + -n);
      if (!n) break;
      const got = new Float32Array(program.memory.buffer, out, n * channels);
      for (let i = 0; i < got.length; i++, at++) if (got[i] !== want[at]) { other++; last = { sample: at, here: got[i], native: want[at] }; worst = Math.max(worst, Math.abs(got[i] - want[at])); }
    }
    x.free(out);
    x.source_close(s);
    return { frames: at / channels, wanted: want.length / channels, other, worst, lossless, last, speed: Math.round(at / channels / rate / (time / 1000)) };
  },
  async current(name, id) { program.exports.player_current(player.p, await open(name), id); player.step(); },
  async next(name, id) { program.exports.player_next(player.p, await open(name), id); player.step(); },
  play() { program.exports.player_play(player.p); player.step(); },
  pause() { program.exports.player_pause(player.p); player.step(); },
  seek(frame) { program.exports.player_seek(player.p, frame); player.step(); },
  volume(gain) { program.exports.player_volume(player.p, gain); player.step(); },
  state() { return { ...player.state(), now: now(), running: player.running, numbers: (program.exports.player_step(player.p, player.running), [...player.numbers.slice(0, 4)]) }; },
  busy(ms) { for (const end = performance.now() + ms; performance.now() < end;); },
};
self.addEventListener('message', async ({ data }) => {
  if (!data.call) return;
  try { postMessage({ call: data.call, result: await calls[data.what](...data.args) }); } catch (e) { postMessage({ call: data.call, error: e.stack || String(e) }); }
});

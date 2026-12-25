// The Worker's side of the sound. It passes the program itself, or blocks of its samples, to the audio thread (worklet.js). It knows nothing about players.
import { now } from './clock.js';

const BLOCKS = 8, STACK = 65536;

export class Output {
  // port: the MessagePort from page.js.
  // program: the result of load().
  // render: the name of an exported function size_t render(arg, float *out, size_t frames, double delay, double rate). delay is the time in seconds until
  //         the last of these frames is heard. The function may leave out the last two parameters.
  // onneed: called when the time set with wake() has come.
  constructor(port, program, render, arg, onneed = () => {}) {
    const { memory, exports } = program;
    Object.assign(this, { port, program, render, arg, onneed, id: 0, on: false, free: [] });
    this.shared = self.crossOriginIsolated;
    this.at = exports.malloc(16);
    this.slot = new Int32Array(memory.buffer, this.at, 3).fill(0); // [id of the context that may render, how many are rendering now, frames until onneed]
    this.stack = exports.malloc(STACK) + STACK;
    port.onmessage = ({ data }) => this.ready(data);
  }

  // Opens a new AudioContext for this format. Resolves to the { rate, channels } that it really has.
  open(rate, channels) {
    this.halt();
    const { module, memory, exports } = this.program, { arg, render, stack } = this;
    this.frames = this.shared ? 1024 : Math.ceil(rate / 25 / 128) * 128; // blocks of 40 ms
    exports.free(this.out);
    this.out = exports.malloc(this.frames * channels * 4);
    this.port.postMessage({ open: ++this.id, rate, channels, options: this.shared ? { module, memory, arg, render, stack, slot: this.at, out: this.out } : {} });
    return new Promise((done) => { this.opened = done; });
  }

  ready({ opened, rate, channels, port }) {
    if (opened !== this.id) return;
    if (this.work) this.work.onmessage = null;
    Object.assign(this, { rate, channels, work: port });
    this.free = this.shared ? [] : Array.from({ length: BLOCKS }, () => new ArrayBuffer(this.frames * channels * 4));
    port.onmessage = ({ data }) => {
      if (data) { this.free.push(data.block); this.fill(data.heard); }
      this.onneed();
    };
    Atomics.store(this.slot, 0, opened);
    this.opened({ rate, channels });
  }

  // The time is a guess, until the first block that comes back tells when it was heard.
  start() { this.on = true; this.fill(now() + 1000); this.port.postMessage({ run: true }); }
  stop() { this.on = false; this.port.postMessage({ run: false }); }
  wake(seconds) { Atomics.store(this.slot, 2, seconds >= 0 ? Math.max(1, seconds * this.rate) : 0); } // calls onneed after this many more seconds of music
  // When this returns, no thread renders any more, until the next context is opened.
  halt() { this.on = false; Atomics.store(this.slot, 0, 0); while (Atomics.load(this.slot, 1)); }

  fill(heard) { // heard: the time at which the last returned block is heard, on the clock of clock.js
    const { exports, memory } = this.program;
    while (this.on && this.free.length) {
      const block = this.free.pop(), ahead = (BLOCKS - this.free.length) * this.frames / this.rate;
      exports[this.render](this.arg, this.out, this.frames, (heard - now()) / 1000 + ahead, this.rate);
      new Float32Array(block).set(new Float32Array(memory.buffer, this.out, this.frames * this.channels));
      this.work.postMessage(block, [block]);
    }
  }
}

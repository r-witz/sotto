// The audio thread. It gets its samples in one of two ways:
//
// shared:  A second instance of the program runs here, in the memory of the first, and renders like the thread of a sound card on other systems. Seconds of
//          music are ready in that memory, so nothing that the Worker or the page does can cause a gap. Pausing and volume take effect at once.
// blocks:  Without cross-origin isolation, memory cannot be shared. The Worker sends blocks of samples, and gets the empty ones back.
class Output extends AudioWorkletProcessor {
  constructor({ processorOptions: o }) {
    super();
    this.o = o;
    this.shift = o.shift; // seconds to add to the time of the context to get the time on clock.js at which a sample is heard. The page updates it every second
    this.blocks = [];
    this.at = 0;       // frames already played of the first block
    this.last = new Float32Array(o.channels);
    this.port.onmessage = ({ data }) => {
      if (typeof data === 'number') this.shift = data;
      else { this.worker = data; data.onmessage = (e) => this.blocks.push(new Float32Array(e.data)); }
    };
    if (o.memory) {
      const imports = {}, trap = () => { throw new Error('not on this thread'); };
      for (const { module, name, kind } of WebAssembly.Module.imports(o.module)) (imports[module] ??= {})[name] = kind === 'function' ? trap : null;
      imports.env.memory = o.memory;
      imports.env.__indirect_function_table = new WebAssembly.Table({ initial: 16384, element: 'anyfunc' });
      const view = new DataView(o.memory.buffer);
      // The only clock of this thread is Date, which jumps when the time of day is changed. So C gets the time at which the first sample of this block is
      // heard.
      imports.wasi_snapshot_preview1.clock_time_get = (id, precision, out) => { view.setBigUint64(out, BigInt(Math.round((currentTime + this.shift) * 1e6)) * 1000n, true); return 0; };
      const { exports } = new WebAssembly.Instance(o.module, imports); // this does not initialise the memory again
      exports.__stack_pointer.value = o.stack;
      this.render = exports[o.render];
      this.slot = new Int32Array(o.memory.buffer, o.slot, 3);
      this.samples = new Float32Array(o.memory.buffer, o.out, 128 * o.channels * 8);
    }
  }

  process(_, [out]) {
    const n = out[0].length;
    return this.o.memory ? this.shared(out, n) : this.sent(out, n);
  }

  shared(out, n) {
    const { slot, samples, o } = this, channels = out.length;
    Atomics.add(slot, 1, 1); // the Worker waits for this to be 0 after it has changed slot 0
    const on = Atomics.load(slot, 0) === o.id;
    // In every case, or the Worker would wait for ever.
    try { if (on) this.render(o.arg, o.out, n, n / sampleRate, sampleRate); } finally { Atomics.sub(slot, 1, 1); }
    // True keeps this processor alive with silence, because its turn is still to come; false ends it.
    if (!on) return Atomics.load(slot, 0) < o.id;
    for (let c = 0; c < channels; c++) for (let i = 0, k = c, to = out[c]; i < n; i++, k += channels) to[i] = samples[k];
    const left = Atomics.sub(slot, 2, n);
    if (left > 0 && left <= n) this.worker?.postMessage(0);
    return true;
  }

  sent(out, n) {
    const channels = out.length, heard = (currentTime + n / sampleRate + this.shift) * 1000;
    for (let i = 0; i < n; i++) {
      const block = this.blocks[0];
      // In a gap the sound fades out, to avoid a click.
      for (let c = 0; c < channels; c++) this.last[c] = out[c][i] = block ? block[this.at * channels + c] : this.last[c] * 0.99;
      if (block && ++this.at * channels === block.length) {
        this.blocks.shift();
        this.at = 0;
        this.worker.postMessage({ block: block.buffer, heard }, [block.buffer]);
      }
    }
    return true;
  }
}
registerProcessor('ae-output', Output);

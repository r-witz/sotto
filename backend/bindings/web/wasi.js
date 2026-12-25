// The system functions (WASI) that C code needs in a page: the clock, random numbers and messages. All others, files among them, answer "not supported".
// The files of sotto.wasm are in files.js.
import { now } from './clock.js';

const ENOTSUP = 58;

export function wasi(module, memory) {
  const view = () => new DataView(memory.buffer);
  const known = {
    // In nanoseconds. id 0 is the time of day, which can be changed by the user. Every other id is the clock of clock.js, which never goes back and is the same
    // in the page and on the audio thread.
    clock_time_get(id, precision, out) {
      view().setBigUint64(out, BigInt(Math.round((id ? now() : Date.now()) * 1000)) * 1000n, true);
      return 0;
    },
    random_get(out, size) {
      for (let at = 0; at < size; at += 65536) { // through a copy, because getRandomValues refuses shared memory
        const some = crypto.getRandomValues(new Uint8Array(Math.min(size - at, 65536)));
        new Uint8Array(memory.buffer).set(some, out + at);
      }
      return 0;
    },
    fd_write(fd, list, count, written) {
      let text = '', all = 0;
      for (let i = 0; i < count; i++) {
        const at = view().getUint32(list + i * 8, true), size = view().getUint32(list + i * 8 + 4, true);
        text += new TextDecoder().decode(new Uint8Array(memory.buffer).slice(at, at + size));
        all += size;
      }
      console.log(text.trimEnd());
      view().setUint32(written, all, true);
      return 0;
    },
    proc_exit(code) { throw new Error('exit ' + code); },
  };
  const all = {};
  for (const { module: from, name } of WebAssembly.Module.imports(module))
    if (from === 'wasi_snapshot_preview1') all[name] = known[name] || (() => ENOTSUP);
  return all;
}

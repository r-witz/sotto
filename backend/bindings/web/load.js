// Loads the program and FFmpeg, two WebAssembly modules, into one memory. Runs in the Worker. SOUND.md says how the program must be linked.
import { wasi } from './wasi.js';

const PAGE = 65536, START = 16 << 20; // must equal the --initial-memory of the program

function memoryOf(most) { // always shared, even when it cannot be sent to other threads, because the modules are built for shared memory
  for (;; most /= 2) {
    try { return new WebAssembly.Memory({ initial: START / PAGE, maximum: most / PAGE, shared: true }); } catch (e) { if (most <= START * 4) throw e; }
  }
}
// The second way works when the server sends the wrong content type.
const compile = (url) => WebAssembly.compileStreaming(fetch(url)).catch(async () => WebAssembly.compile(await (await fetch(url)).arrayBuffer()));

// program, ffmpeg: the URLs of the two files.
// imports: the JavaScript functions that the program imports, by module and name, or a function that takes the memory and returns them. They take
//          precedence over those of wasi.js.
// most: the maximum size of the memory in bytes. It is halved until the browser accepts it.
export async function load({ program, ffmpeg, imports = {}, most = 1 << 30 }) {
  const [module, second] = await Promise.all([compile(program), compile(ffmpeg)]);
  const memory = memoryOf(most), table = new WebAssembly.Table({ initial: 16384, element: 'anyfunc' });
  const env = { memory, __indirect_function_table: table };
  const ff = await WebAssembly.instantiate(second, { env, wasi_snapshot_preview1: wasi(second, memory) });
  ff.exports._initialize();
  const own = typeof imports === 'function' ? imports(memory) : imports;
  const { exports } = await WebAssembly.instantiate(module, { ...own, env: { ...ff.exports, ...own.env, ...env }, wasi_snapshot_preview1: { ...wasi(module, memory), ...own.wasi_snapshot_preview1 } });
  exports._initialize?.();
  return { module, memory, exports };
}

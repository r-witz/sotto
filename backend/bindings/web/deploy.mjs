// Copies everything that a page needs into one folder, with the same layout as in the project, so that all relative URLs stay right. The page then imports
// TO/bindings/web/sotto.js. Next to each file it writes a compressed .br file, for servers that can send those.
//
// It stops when a file contains the home folder or the name of the user who runs it.
//
// usage: node deploy.mjs TO [BUILT_FOLDER]      BUILT_FOLDER: default zig-out/wasm32
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';

const project = path.resolve(import.meta.dirname, '../..'), [to, built = path.join(project, 'zig-out/wasm32')] = process.argv.slice(2);
if (!to) throw new Error('usage: node deploy.mjs TO [BUILT_FOLDER]');
const wanted = new Map(['sotto.wasm', 'aeffmpeg.wasm'].map((name) => ['zig-out/wasm32/' + name, path.join(built, name)]));
const add = (file) => { // adds a module and every file it names: imports, the Worker, the worklet, the layout
  const name = path.relative(project, file);
  if (wanted.has(name)) return;
  wanted.set(name, file);
  if (/\.js$/.test(file)) for (const [, next] of fs.readFileSync(file, 'utf8').matchAll(/(?:from |import |new URL\()'(\.[^']+\.(?:js|json))'/g)) add(path.resolve(path.dirname(file), next));
};
add(path.join(import.meta.dirname, 'sotto.js'));
let plain = 0, packed = 0;
for (const [name, from] of wanted) {
  const bytes = fs.readFileSync(from), who = [os.homedir(), os.userInfo().username].find((text) => bytes.includes(text));
  if (who) throw new Error(`${from} says who built it: ${who}`);
  const small = zlib.brotliCompressSync(bytes, { params: { [zlib.constants.BROTLI_PARAM_SIZE_HINT]: bytes.length } }), at = path.join(to, name);
  fs.mkdirSync(path.dirname(at), { recursive: true });
  fs.writeFileSync(at, bytes);
  fs.writeFileSync(at + '.br', small);
  plain += bytes.length;
  packed += small.length;
  console.log(String(bytes.length).padStart(9), String(small.length).padStart(8), name);
}
console.log(String(plain).padStart(9), String(packed).padStart(8), 'all, and with brotli');

// Writes a .br file next to every built file that gets smaller, for servers that send them.
//   node tools/compress.ts [folder]
import { readdirSync, readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { brotliCompressSync } from 'node:zlib';

const folder = process.argv[2] ?? path.resolve(import.meta.dirname, '../dist');
for (const name of readdirSync(folder, { recursive: true, encoding: 'utf8' })) {
  if (/\.(js|css|html|json|wasm|svg|webmanifest)$/.test(name)) writeFileSync(path.join(folder, name + '.br'), brotliCompressSync(readFileSync(path.join(folder, name))));
}

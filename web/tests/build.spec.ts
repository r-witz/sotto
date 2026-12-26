// What the built files must be like.
import { readdirSync, readFileSync } from 'node:fs';
import { homedir, userInfo } from 'node:os';
import path from 'node:path';
import { brotliCompressSync, gzipSync } from 'node:zlib';
import { expect, test } from '@playwright/test';

const folder = path.resolve(import.meta.dirname, '../dist');
const files = readdirSync(folder, { recursive: true, encoding: 'utf8' }).filter((name) => /\.\w+$/.test(name));
const read = (form: RegExp) => files.filter((name) => form.test(name)).map((name) => readFileSync(path.join(folder, name)));

const sizes = (scripts: Buffer[]) => {
  const sum = (pack: (script: Buffer) => Buffer) => scripts.reduce((all, script) => all + pack(script).length, 0) / 1000;
  return { brotli: sum((script) => brotliCompressSync(script)), gzip: sum((script) => gzipSync(script, { level: 9 })) };
};

// Without the backend's files: their names are backend, worker and worklet.
test('the first file is less than 50 KB of compressed JavaScript', () => {
  const { brotli, gzip } = sizes(read(/(^|\/)index-[^/]*\.js$/));
  console.log(`first file: ${brotli.toFixed(1)} KB with Brotli, ${gzip.toFixed(1)} KB with gzip`);
  expect(brotli).toBeGreaterThan(1);
  expect(gzip).toBeLessThan(50);
});

/** What was reached, in KB with Brotli. It may only go down. Whoever has to raise it says why in README.md, under "Small code". */
const CEILING = 65.5;

test('the app does not grow', () => {
  // Everything together, also src/more.ts and the service worker (worker.js).
  const { brotli, gzip } = sizes(read(/(^|\/)(?!(?:backend|worker|worklet)-)[^/]*\.js$/));
  console.log(`all: ${brotli.toFixed(1)} KB with Brotli, ${gzip.toFixed(1)} KB with gzip`);
  expect(brotli).toBeLessThan(CEILING);
});

test('the frosted glass survives in the style sheet', () => {
  const css = read(/\.css$/).join('\n');
  // Vite's minifier drops the standard property when it comes before the one with the prefix. Firefox knows only the standard one.
  const count = (form: RegExp) => css.match(form)?.length ?? 0;
  expect(count(/[;{]backdrop-filter:(?!none)/g)).toBeGreaterThan(3);
  expect(count(/[;{]backdrop-filter:/g)).toBe(count(/-webkit-backdrop-filter:/g));
});

test('nothing tells on whose computer it was built', () => {
  for (const name of files) {
    const text = readFileSync(path.join(folder, name), 'latin1');
    for (const secret of [homedir(), userInfo().username]) expect(text.includes(secret), `${secret} in ${name}`).toBe(false);
  }
});

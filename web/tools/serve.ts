// Serves the built app, as a real server should: with the two headers that the sound needs, compressed files, and index.html for every address of the app.
//   node tools/serve.ts [port] [folder]
import { createReadStream, existsSync, statSync } from 'node:fs';
import { createServer } from 'node:http';
import path from 'node:path';

const types: Record<string, string> = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.wasm': 'application/wasm', '.svg': 'image/svg+xml', '.png': 'image/png',
  '.ico': 'image/x-icon', '.woff2': 'font/woff2', '.webmanifest': 'application/manifest+json',
};

export function serve(port: number, folder: string) {
  const root = path.resolve(folder);
  const server = createServer((request, response) => {
    const address = decodeURIComponent(new URL(request.url!, 'http://localhost').pathname);
    let file = path.join(root, address);
    if (!file.startsWith(root + path.sep) || !existsSync(file) || !statSync(file).isFile()) {
      // A missing file is missing. Everything without an ending is a page of the app.
      if (path.extname(address)) { response.writeHead(404).end(); return; }
      file = path.join(root, 'index.html');
    }
    const packed = existsSync(file + '.br') && /\bbr\b/.test(String(request.headers['accept-encoding']));
    response.writeHead(200, {
      'Content-Type': types[path.extname(file)] ?? 'application/octet-stream',
      // Files in assets have their contents in their name, so they never change.
      'Cache-Control': file.startsWith(path.join(root, 'assets')) ? 'public, max-age=31536000, immutable' : 'no-cache',
      'Cross-Origin-Opener-Policy': 'same-origin',
      // The service worker goes without, so that it can find out whether a server answers at all.
      ...(address === '/worker.js' ? {} : { 'Cross-Origin-Embedder-Policy': 'require-corp' }),
      Vary: 'Accept-Encoding',
      ...(packed ? { 'Content-Encoding': 'br' } : {}),
    });
    createReadStream(packed ? file + '.br' : file).pipe(response);
  });
  return new Promise<typeof server>((done) => { server.listen(port, '127.0.0.1', () => done(server)); });
}

if (import.meta.main) {
  const [port = '4173', folder = path.resolve(import.meta.dirname, '../dist')] = process.argv.slice(2);
  await serve(Number(port), folder);
  console.log(`http://localhost:${port}/`);
}

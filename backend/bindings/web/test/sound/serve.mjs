// A web server for the tests. It serves bindings/web as /, WORK_DIR as /work and the built FFmpeg as /ffmpeg. With isolated, it sends the headers that allow
// shared memory.
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';

const web = path.resolve(import.meta.dirname, '../..'), ffmpeg = path.resolve(web, '../../vendor/ffmpeg/out/wasm32/lib');
const types = { '.js': 'text/javascript', '.html': 'text/html', '.wasm': 'application/wasm' };

export function serve(work, isolated) {
  const server = http.createServer((q, a) => {
    const url = decodeURIComponent(q.url.split('?')[0]), at = { work, ffmpeg }[url.split('/')[1]], file = at ? path.join(at, url.slice(url.indexOf('/', 1))) : path.join(web, url);
    if (!fs.existsSync(file) || fs.statSync(file).isDirectory()) { a.writeHead(404); return a.end(); }
    const head = { 'content-type': types[path.extname(file)] || 'application/octet-stream', 'cache-control': 'no-store' };
    if (isolated) Object.assign(head, { 'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'require-corp' });
    a.writeHead(200, head);
    fs.createReadStream(file).pipe(a);
  });
  return new Promise((done) => server.listen(0, '127.0.0.1', () => done(server)));
}

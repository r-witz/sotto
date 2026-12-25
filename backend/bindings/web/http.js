// The HTTP requests of the library, and the tokens of servers. Runs in the Worker.
const NO_CONNECTION = -7, SERVER = -9;
const PATIENCE = 1500; // ms, for a request that blocks the whole Worker

export class Http {
  // answered() is called when data has arrived, and crashed(error) when the library cannot go on.
  constructor(answered, crashed) { this.answered = answered; this.crashed = crashed; this.running = new Map(); }
  connect(native, handle) { this.native = native; this.handle = handle; } // call it before the first request. handle() returns the sotto *

  start(id, method, url, headers, body, background) {
    const stop = new AbortController();
    this.running.set(id, stop);
    this.run(id, url, { method, headers, body, signal: stop.signal, priority: background ? 'low' : 'auto', credentials: 'omit', cache: 'no-store', referrerPolicy: 'no-referrer' });
  }
  cancel(id) { this.running.get(id)?.abort(); this.running.delete(id); }
  async run(id, url, how) {
    const tell = (name, ...args) => { // returns false when the request was cancelled in the meantime
      if (!this.running.has(id)) return false;
      try { this.native.call(name, this.handle(), id, ...args); } catch (e) { this.running.clear(); this.crashed(e); return false; }
      this.native.done();
      this.answered();
      return true;
    };
    let problem = 0;
    try {
      const answer = await fetch(url, how), headers = [...answer.headers];
      // The browser unpacks a compressed answer, and content-length is wrong then. A server of another origin may not tell that it was compressed, so the
      // length counts only for this origin, and for requests with a Range, which are never compressed.
      const sure = 'Range' in how.headers || (new URL(url).origin === self.location.origin && !answer.headers.has('content-encoding'));
      const list = headers.filter(([name]) => name !== 'content-encoding' && (sure || name !== 'content-length')).flat();
      if (!tell('sotto_http_head', answer.status, this.native.pairs(list))) return;
      for (const reader = answer.body?.getReader(); reader;) {
        const { done, value } = await reader.read();
        if (done) break;
        if (!tell('sotto_http_body', value, value.length)) return;
      }
    } catch { problem = NO_CONNECTION; } // the browser does not tell the reason: no network, missing CORS headers or a bad certificate
    tell('sotto_http_done', problem);
    this.running.delete(id);
  }

  // A synchronous request, which only a Worker may make. Nothing else runs until it ends. Returns the bytes, or a problem.
  now(url, headers) {
    const request = new XMLHttpRequest();
    try {
      request.open('GET', url, false);
      request.responseType = 'arraybuffer';
      request.timeout = PATIENCE; // a sleeping server, or a phone in a tunnel, gives no answer at all
      for (const name in headers) if (!hidden(name)) request.setRequestHeader(name, headers[name]);
      request.send();
    } catch { return NO_CONNECTION; }
    if ('Range' in headers ? request.status !== 206 : request.status !== 200) return SERVER;
    return new Uint8Array(request.response);
  }
}

// The tokens, in a file of the private storage. A page has no keychain, and every place it has can be read by any script of the same site.
export class Secrets {
  constructor(disk) {
    this.disk = disk;
    const node = disk.find('secrets'), bytes = new Uint8Array(node?.size ?? 0);
    if (node) disk.read(node, bytes, 0);
    try { this.all = new Map(JSON.parse(new TextDecoder().decode(bytes))); } catch { this.all = new Map(); }
  }
  get(key) { return this.all.get(key); }
  set(key, value) { // '' deletes the key
    const { disk } = this, node = disk.find('secrets.new') ?? disk.make('secrets.new', false);
    if (value) this.all.set(key, value); else this.all.delete(key);
    disk.resize(node, 0);
    disk.write(node, new TextEncoder().encode(JSON.stringify([...this.all])), 0);
    disk.rename(node, 'secrets');
    disk.save(true);
  }
}
// The browser sets these itself, and refuses them from a script.
const hidden = (name) => /^(accept-encoding|host|user-agent|connection|content-length)$/i.test(name);

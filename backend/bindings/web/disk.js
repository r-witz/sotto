// A small file system inside the private storage of a page (OPFS). It runs in the Worker, and knows nothing about WASI or picked folders: see files.js.
//
// C expects to open a file at once, but a browser opens one only through a promise, and opening hundreds takes up to half a second at every start. So
// this keeps three files open all the time: `data` holds the blocks of all files, and two logs take turns in recording which blocks belong to which file.
//
// It gives the guarantees that C code expects of a disk:
// - After a power cut, everything from before the last sync is there. Later changes may be there or not, but creating, renaming or deleting a file is
//   never half done.
// - After the tab was killed, everything is there that C did up to some moment, which is the last save() or later. No change is there without the
//   changes that came before it.
const BLOCK = 4096, HEAD = 16, AHEAD = 256, MANY = 4096; // AHEAD: most extra blocks for a growing file. MANY: how many freed blocks are worth a sync
const MARK = 0x31646f73; // "sod1"

export class Node {
  static count = 0;
  // logged: up to this size, a log may already say that the bytes are there.
  constructor(path, folder) { Object.assign(this, { path, id: ++Node.count, size: 0, time: Date.now(), children: folder ? new Map() : null, parts: [], room: 0, logged: 0, open: 0, gone: false }); }
}
export const hash = (turn, bytes) => { let h = 0x811c9dc5 ^ turn; for (let i = 0; i < bytes.length; i++) h = Math.imul(h ^ bytes[i], 0x01000193); return h >>> 0; };
const blocks = (size) => Math.ceil(size / BLOCK);
const split = (path) => { const at = path.lastIndexOf('/'); return [path.slice(0, Math.max(at, 0)), path.slice(at + 1)]; };
const put = (file, bytes, at) => { if (file.write(bytes, { at }) !== bytes.length) throw new DOMException('the disk is full', 'QuotaExceededError'); };

export class Disk {
  static LOG = 65536; // a log is rewritten when it is this much larger than four times its first group
  // data and the two logs are of the type FileSystemSyncAccessHandle, or behave like it.
  constructor(data, logs) {
    // wet and damp: `data` and the log have writes that are not synced. True at first, because what a killed tab wrote may not be on the disk yet.
    Object.assign(this, { data, root: new Node('', true), used: 0, free: [], later: [], freed: 0, changed: new Map(), news: false, wet: true, damp: true });
    const read = logs.map(readLog), best = read[1].turn > read[0].turn ? 1 : 0, { records, ...log } = read[best];
    this.log = { ...log, file: logs[best] };
    this.other = logs[1 - best];
    // Removes an incomplete group, and whole ones after it that must not count later.
    if (this.log.file.getSize() > log.end) { this.log.file.truncate(log.end); this.log.file.flush(); }
    for (const record of records) this.apply(record);
    this.findFree();
  }

  // ---- Names ----
  find(path) { let node = this.root; for (const name of path.split('/')) if (name) node = node?.children?.get(name); return node; }
  put(node) { const [up, name] = split(node.path); this.find(up).children.set(name, node); this.changed.set(node.path, node); this.news = true; return node; }
  take(node) { const [up, name] = split(node.path); this.find(up).children.delete(name); this.changed.set(node.path, null); this.news = true; }
  make(path, folder) { return this.put(new Node(path, folder)); }
  remove(node) {
    this.take(node);
    node.gone = true;
    if (!node.open) this.shrink(node, 0);
  }
  rename(node, path) { // replaces a file that already has this name
    const there = this.find(path);
    if (there === node) return;
    if (there) this.remove(there);
    this.take(node);
    node.path = path;
    this.put(node);
  }
  touched(node, time = Date.now()) { node.time = time; if (!node.gone) this.changed.set(node.path, node); }
  close(node) { if (!--node.open) this.shrink(node, node.gone ? 0 : node.size); }

  // ---- Bytes ----
  each(node, at, size, use) { // calls use(place, size) for each piece of these bytes in `data`
    for (let i = 0, from = 0; size > 0; i += 2) {
      const room = node.parts[i + 1] * BLOCK, skip = at - from;
      if (skip < room) { const n = Math.min(size, room - skip); use(node.parts[i] * BLOCK + skip, n); at += n; size -= n; }
      from += room;
    }
  }
  read(node, bytes, at) {
    const size = Math.max(0, Math.min(bytes.length, node.size - at));
    let done = 0;
    this.each(node, at, size, (place, n) => {
      const got = this.data.read(bytes.subarray(done, done + n), { at: place });
      if (got < n && place + got < this.data.getSize()) throw new Error('the storage gave less than it has');
      if (got < n) bytes.fill(0, done + got, done + n); // a power cut came before these bytes reached the disk
      done += n;
    });
    return size;
  }
  // Overwriting bytes takes effect at once, but names and sizes only when they are in the log. So earlier changes of those are logged first.
  settle(node, at) { if (this.news && at < node.logged) this.save(false); }
  write(node, bytes, at) {
    if (at > node.size) this.resize(node, at);
    if (at + bytes.length > node.room) this.grow(node, at + bytes.length);
    this.settle(node, at);
    let done = 0;
    this.wet = true;
    this.each(node, at, bytes.length, (place, n) => { put(this.data, bytes.subarray(done, done + n), place); done += n; });
    if (at + bytes.length > node.size) { node.size = at + bytes.length; this.news = true; }
    this.touched(node);
    return bytes.length;
  }
  resize(node, size) {
    if (size > node.room) this.grow(node, size);
    if (size > node.size) this.settle(node, node.size);
    if (size !== node.size) this.news = true;
    for (let n; (n = Math.min(size - node.size, 1 << 16)) > 0; node.size += n) {
      const zeros = new Uint8Array(n);
      this.wet = true;
      this.each(node, node.size, n, (place, n) => put(this.data, zeros.subarray(0, n), place));
    }
    if (size < node.size) this.shrink(node, size);
    node.size = size;
    this.touched(node);
  }

  // ---- Blocks ----
  grow(node, size) {
    if (this.freed > MANY) this.save(true);
    const { parts } = node, { free } = this, has = blocks(node.room);
    let need = Math.max(blocks(size) - has, Math.min(has, AHEAD));
    node.room += need * BLOCK;
    while (need) {
      const end = parts.length ? parts.at(-2) + parts.at(-1) : -1;
      let i = free.findIndex(([at]) => at === end); // best: directly behind the blocks it has
      if (i < 0 && end !== this.used) i = free.findIndex(([, n]) => n >= Math.min(need, 16));
      const n = i < 0 ? need : Math.min(need, free[i][1]), at = i < 0 ? this.used : free[i][0];
      if (i < 0) this.used += n;
      else if (n === free[i][1]) free.splice(i, 1);
      else { free[i][0] += n; free[i][1] -= n; }
      if (at === end) parts[parts.length - 1] += n; else parts.push(at, n);
      need -= n;
    }
  }
  giveBack(at, n) { if (n) { this.later.push([at, n]); this.freed += n; } }
  shrink(node, size) { // frees the blocks behind size
    const { parts } = node;
    let much = blocks(node.room) - blocks(size);
    if (much <= 0) return;
    node.room -= much * BLOCK;
    node.logged = Math.min(node.logged, node.room);
    for (let n; much; much -= n) {
      n = Math.min(much, parts.at(-1));
      this.giveBack(parts.at(-2) + parts.at(-1) - n, n);
      if (n === parts.at(-1)) parts.length -= 2; else parts[parts.length - 1] -= n;
    }
    if (!node.gone) this.changed.set(node.path, node);
  }
  // Freed blocks may be used again only when no log on the disk says any more that they belong to a file.
  release() {
    if (!this.freed) return;
    const all = this.free.concat(this.later).sort((a, b) => a[0] - b[0]);
    Object.assign(this, { free: [], later: [], freed: 0 });
    for (const [at, n] of all) { const last = this.free.at(-1); if (last && last[0] + last[1] === at) last[1] += n; else this.free.push([at, n]); }
    const last = this.free.at(-1);
    if (last[0] + last[1] !== this.used) return;
    this.used = this.free.pop()[0];
    this.data.truncate(this.used * BLOCK);
  }
  findFree() {
    const all = [], walk = (node) => { for (let i = 0; i < node.parts.length; i += 2) all.push(node.parts.slice(i, i + 2)); node.children?.forEach(walk); };
    walk(this.root);
    for (const [at, n] of all.sort((a, b) => a[0] - b[0])) { this.giveBack(this.used, at - this.used); this.used = at + n; }
  }

  // ---- The log ----
  // A log consists of groups of records. Its first group describes all files, the others only changes. Of the two logs, the one with the higher turn counts.
  apply([path, size, time, ...parts]) {
    if (size === -1) { const [up, name] = split(path); return void this.find(up)?.children?.delete(name); }
    let node = this.root, at = '';
    for (const part of split(path)[0].split('/')) if (part) { // the record of a folder may come after those of its files
      at += (at && '/') + part;
      if (!node.children.get(part)?.children) node.children.set(part, new Node(at, true));
      node = node.children.get(part);
    }
    const name = split(path)[1];
    if (size === undefined) { if (!node.children.get(name)?.children) node.children.set(name, new Node(path, true)); return; }
    const file = Object.assign(new Node(path, false), { size, time, parts, logged: size });
    for (let i = 1; i < parts.length; i += 2) file.room += parts[i] * BLOCK;
    node.children.set(name, file);
  }
  end() { this.save(true); for (const file of [this.data, this.log.file, this.other]) file.close(); }
  // Writes the changes of names, sizes and blocks to the log. With sync, it returns when everything is on the disk.
  save(sync) {
    if (sync && this.wet) { this.data.flush(); this.wet = false; }
    if (this.changed.size) {
      const { log } = this;
      if (!log.end || log.end > Disk.LOG + 4 * log.first) this.turn();
      else log.end += writeGroup(log.file, log.end, log.turn, this.changed);
      for (const node of this.changed.values()) if (node) node.logged = node.size;
      this.changed.clear();
      this.news = false;
      this.damp = true;
    }
    if (!sync) return;
    if (this.damp) { this.log.file.flush(); this.damp = false; }
    this.release();
  }
  turn() { // writes everything to the other log. The current one must be on the disk first, because it counts until the new one is there
    const all = new Map(), walk = (node) => { if (node.path) all.set(node.path, node); node.children?.forEach(walk); };
    if (this.damp) this.log.file.flush();
    walk(this.root);
    this.other.truncate(0);
    const { file, turn } = this.log, end = writeGroup(this.other, 0, turn + 1, all);
    this.log = { file: this.other, turn: turn + 1, end, first: end };
    this.other = file;
  }
}

// ---- Opening ----
// A file is created only when the browser itself reports that it does not exist. Any other error must not be mistaken for an empty library, so the call is
// repeated for a while, and then fails.
const IN_USE = -11, NOT_ALLOWED = -5;
async function insist(f) { // tries for 2 s, because a tab or browser that is just closing keeps its files for a moment
  for (let i = 0; ; i++) try { return await f(); } catch (e) {
    const locked = e.name === 'NoModificationAllowedError' || e.name === 'InvalidStateError'; // WebKit reports the second one
    if (i === 40) throw Object.assign(new Error('no storage: ' + e, { cause: e }), { problem: locked ? IN_USE : NOT_ALLOWED });
    await new Promise((done) => setTimeout(done, 50));
  }
}
const stubborn = (file) => Object.fromEntries(['read', 'write', 'truncate', 'getSize', 'flush', 'close'].map((name) => [name, (...args) => {
  for (let i = 1; ; i++) try { return file[name](...args); } catch (e) { if (i === 3 || e.name === 'QuotaExceededError') throw e; }
}]));
// storage is navigator.storage, or behaves like it. When this rejects, the error has a `problem` of sotto.h, and nothing was written.
export async function openDisk(name, storage = navigator.storage) {
  const folder = await insist(async () => (await storage.getDirectory()).getDirectoryHandle(name, { create: true })), files = [];
  for (const name of ['data', 'names.0', 'names.1']) {
    const file = await insist(() => folder.getFileHandle(name, { create: true }));
    files.push(stubborn(await insist(() => file.createSyncAccessHandle())));
  }
  return insist(() => new Disk(files[0], files.slice(1)));
}

const record = ([path, node]) => (!node ? [path, -1] : node.children ? [path] : [path, node.size, node.time, ...node.parts]);
function writeGroup(file, at, turn, nodes) { // returns its size
  const text = new TextEncoder().encode(JSON.stringify([...nodes].map(record))), all = new Uint8Array(HEAD + text.length);
  new Uint32Array(all.buffer, 0, 4).set([MARK, turn, text.length, hash(turn, text)]);
  all.set(text, HEAD);
  put(file, all, at);
  return all.length;
}
function readLog(file) {
  const all = new Uint8Array(file.getSize()), view = new DataView(all.buffer), log = { turn: 0, end: 0, first: 0, records: [] };
  if (file.read(all, { at: 0 }) !== all.length) throw new Error('a log could not be read'); // if this passed for a shorter log, the rest would be cut off
  while (log.end + HEAD <= all.length) {
    const [mark, turn, size, sum] = [0, 4, 8, 12].map((at) => view.getUint32(log.end + at, true)), text = all.subarray(log.end + HEAD, log.end + HEAD + size);
    if (mark !== MARK || (log.turn && turn !== log.turn) || text.length < size || hash(turn, text) !== sum) break;
    for (const r of JSON.parse(new TextDecoder().decode(text))) log.records.push(r);
    log.turn = turn;
    log.end += HEAD + size;
    log.first ||= log.end;
  }
  return log;
}

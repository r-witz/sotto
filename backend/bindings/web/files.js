// The files that C code sees in a page, through the functions of WASI. /data is the disk of disk.js, and /music has the folders that the user picked, which
// cannot be changed. Runs in the Worker.
import { hash, Node } from './disk.js';

const AGAIN = 6, BADF = 8, EXIST = 20, INVAL = 28, IO = 29, ISDIR = 31, NOENT = 44, NOSPC = 51, NOTDIR = 54, NOTEMPTY = 55, ROFS = 69;
const FOLDER = 3, FILE = 4, CREATE = 1, DIRECTORY = 2, EXCLUSIVE = 4, TRUNCATE = 8; // the numbers of WASI
// Reading from a picked file takes 0.1 to 2 ms, for 1 byte as well as for 100,000, because another process does it. So more is read than was requested.
const EDGE = 16384, TOGETHER = 16, AHEAD = 65536, MORE = 262144; // EDGE: how much tags.c reads first. Most formats have more tags at the end
const MARK = 4096; // so many bytes at the start of a file tell whether it is still the same one
// Other browsers refuse to read a file that has changed since it was picked. Firefox 162 reads the new one, up to the old size.
const READS_CHANGED = /Firefox/.test(globalThis.navigator?.userAgent);
const HEAD_ONLY = /\.(flac|wav|aiff?|dsf|dff|wv)$/i, BESIDE = /\.(jpe?g|png|webp|gif|bmp|tiff?|txt|lrc|cue|log|nfo|pdf|m3u8?|md5|sfv|accurip)$/i;

const folder = () => ({ id: ++Node.count, children: new Map(), size: 0, time: 0 }); // a picked folder, one inside it, or / and /music
class Refused extends Error { constructor(errno) { super('errno ' + errno); this.errno = errno; } }
const refuse = (errno) => { throw new Refused(errno); };
const cut = ({ blob, start }, from, end) => blob.slice(start + from, start + end); // bytes of a picked file
// The private storage failed. This stops the library, because C code would otherwise go on without the data it could not read, and overwrite it.
export class Broken extends Error {}

export class Files {
  constructor(memory) {
    const root = folder();
    root.children.set('music', this.music = folder());
    Object.assign(this, { memory, fds: [null, null, null, { node: root, at: 0 }], reader: new FileReaderSync(), edges: new Map() });
  }
  use(disk) { this.disk = disk; this.fds[3].node.children.set('data', disk.root); } // call it before any other file is opened
  get bytes() { const b = this.memory.buffer; return this.u8?.buffer === b ? this.u8 : (this.u8 = new Uint8Array(b)); }
  get view() { const b = this.memory.buffer; return this.dv?.buffer === b ? this.dv : (this.dv = new DataView(b)); }
  text(at, size) { return new TextDecoder().decode(this.bytes.slice(at, at + size)); }

  // ---- Picked folders ----
  // A new folder is empty, and replaces one of the same name. Until ready(), every access to it fails with "try again".
  mount(name) { const top = { ...folder(), wait: true }; this.music.children.set(name, top); return top; }
  has(name, top) { return this.music.children.get(name) === top; } // false when it was removed or replaced
  ready(name) { this.music.children.get(name).wait = false; }
  // files: [path, File] pairs. Do not pass too many at once: in WebKit, reading a size for the first time asks another process. They are joined into one
  // blob, because Chromium spends 8 KB on each blob that a page keeps, which is 900 MB for 110,000 files. A slice of the joined blob reads only its own file,
  // so when a file is gone or has changed, the others can still be read.
  add(name, files) {
    const top = this.music.children.get(name);
    if (!top) return;
    const blob = new Blob(files.map(([, file]) => file));
    let start = 0;
    for (const [path, { size, lastModified }] of files) {
      const parts = path.split('/'), last = parts.pop();
      let node = top;
      for (const part of parts) {
        if (!node.children.get(part)?.children) node.children.set(part, folder());
        node = node.children.get(part);
      }
      node.children.set(last, { id: ++Node.count, children: null, blob, start, size, time: lastModified, up: node });
      start += size;
    }
  }
  unmount(name) { this.music.children.delete(name); }
  readPicked(file, to, at) {
    const { node } = file, size = Math.max(0, Math.min(to.length, node.size - at)), has = (part) => part && at >= part.from && at + size <= part.from + part.bytes.length;
    let part = [file.part, ...(this.edges.get(node) ?? [])].find(has);
    if (!part && !file.part && !at && size <= EDGE) part = this.readEdges(node).find(has);
    if (!part) {
      // It continues where the last read ended, as playback does, so read more.
      const goes = file.part && at >= file.part.from && at <= file.part.from + file.part.bytes.length;
      part = { from: at, bytes: this.readSame(node, at, Math.min(node.size, at + Math.max(size, goes ? MORE : AHEAD))) };
      file.part = size < part.bytes.length ? part : null;
    }
    to.set(part.bytes.subarray(at - part.from, at - part.from + size));
    return size;
  }
  // The same as reading a part of the file, but in Firefox it also reads the start again, and fails when that is not what it was at the first time.
  readSame(node, from, end) {
    if (!READS_CHANGED) return this.readBlob(cut(node, from, end));
    const head = Math.min(node.size, MARK), bytes = this.readBlob(new Blob([cut(node, 0, head), cut(node, from, end)]));
    return this.same(node, bytes) ? bytes.subarray(head) : refuse(IO);
  }
  same(node, bytes) { const mark = hash(0, bytes.subarray(0, Math.min(node.size, MARK))); return (node.mark ??= mark) === mark; }
  // Fails when the file is gone, or has changed since it was picked.
  readBlob(blob) { try { return new Uint8Array(this.reader.readAsArrayBuffer(blob)); } catch { return refuse(IO); } }
  // Reads the start and the end of a file, together with those of the next files in its folder, which a scan needs next. Sixteen files in one read take a
  // quarter to a half of the time of sixteen reads.
  readEdges(node, together = TOGETHER) {
    const { up } = node, all = (up.order ??= [...up.children].filter(([name, n]) => n.blob && !BESIDE.test(name)).sort(([a], [b]) => (a < b ? -1 : 1)).map(([name, n]) => ({ n, head: HEAD_ONLY.test(name) })));
    const i = all.findIndex(({ n }) => n === node), parts = [];
    for (const { n, head } of i < 0 ? [{ n: node, head: true }] : all.slice(i, i + together)) {
      const whole = !head && n.size <= 2 * EDGE;
      parts.push({ n, from: 0, end: Math.min(n.size, whole ? 2 * EDGE : EDGE) });
      if (!head && !whole) parts.push({ n, from: n.size - EDGE, end: n.size });
    }
    let bytes;
    try { bytes = this.readBlob(new Blob(parts.map(({ n, from, end }) => cut(n, from, end)))); } catch (e) {
      if (together === 1) throw e;
      return this.readEdges(node, 1); // one of them may be gone, so read only this one
    }
    this.edges.clear();
    let at = 0;
    for (const { n, from, end } of parts) {
      const part = { from, bytes: bytes.subarray(at, at += end - from) };
      if (!from) this.edges.set(n, READS_CHANGED && !this.same(n, part.bytes) ? null : []);
      this.edges.get(n)?.push(part);
    }
    return this.edges.get(node) ?? refuse(IO);
  }

  // ---- Paths and file descriptors ----
  fd(fd) { return this.fds[fd] ?? refuse(BADF); }
  // Returns [node or undefined, its folder, its name].
  at(fd, path, size) {
    let node = this.fd(fd).node, up = null, name = '';
    for (const part of this.text(path, size).split('/')) if (part && part !== '.') {
      if (!node) refuse(NOENT);
      if (!node.children) refuse(NOTDIR);
      if (node.wait) refuse(AGAIN);
      up = node;
      name = part;
      node = node.children.get(part);
    }
    return [node, up, name];
  }
  own(node) { if (!(node instanceof Node)) refuse(ROFS); return node; } // refuses everything that C may not change
  inside(up, name) { return this.own(up).path ? up.path + '/' + name : name; }
  stat(node, out) {
    const { view } = this, time = BigInt(Math.trunc(node.time)) * 1000000n;
    view.setBigUint64(out, 1n, true);
    view.setBigUint64(out + 8, BigInt(node.id), true);
    view.setBigUint64(out + 16, BigInt(node.children ? FOLDER : FILE), true);
    view.setBigUint64(out + 24, node.gone ? 0n : 1n, true);
    view.setBigUint64(out + 32, BigInt(node.size), true);
    for (const at of [40, 48, 56]) view.setBigUint64(out + at, time, true);
  }
  move(fd, list, count, done, at, use) { // for the four functions that read and write. Calls use() for each buffer in the list
    const file = this.fd(fd), { view } = this;
    if (file.node.children) refuse(ISDIR);
    let all = 0;
    for (let i = 0; i < count; i++) {
      const place = view.getUint32(list + i * 8, true), size = view.getUint32(list + i * 8 + 4, true);
      const n = use(file, this.bytes.subarray(place, place + size), (at ?? file.at) + all);
      all += n;
      if (n < size) break;
    }
    if (at === undefined) file.at += all;
    view.setUint32(done, all, true);
  }
  read(file, to, at) { return file.node.blob ? this.readPicked(file, to, at) : this.disk.read(file.node, to, at); }
  write(file, from, at) { return this.disk.write(this.own(file.node), from, at); }

  // ---- WASI ----
  functions() {
    const all = {
      fd_prestat_get: (fd, out) => { if (fd !== 3) refuse(BADF); this.view.setUint32(out, 0, true); this.view.setUint32(out + 4, 1, true); },
      fd_prestat_dir_name: (fd, out) => { if (fd !== 3) refuse(BADF); this.bytes[out] = 47; },
      fd_fdstat_get: (fd, out) => {
        const { view } = this, type = fd < 3 ? 2 : this.fd(fd).node.children ? FOLDER : FILE;
        view.setUint32(out, type, true);
        view.setUint32(out + 4, 0, true);
        view.setBigUint64(out + 8, ~0n, true);
        view.setBigUint64(out + 16, ~0n, true);
      },
      fd_advise: () => {},
      fd_close: (fd) => { const { node } = this.fd(fd); this.fds[fd] = undefined; if (node instanceof Node && !node.children) this.disk.close(node); },
      fd_filestat_get: (fd, out) => this.stat(this.fd(fd).node, out),
      fd_filestat_set_size: (fd, size) => this.disk.resize(this.own(this.fd(fd).node), Number(size)),
      fd_read: (fd, list, count, done) => this.move(fd, list, count, done, undefined, (f, to, at) => this.read(f, to, at)),
      fd_pread: (fd, list, count, at, done) => this.move(fd, list, count, done, Number(at), (f, to, at) => this.read(f, to, at)),
      fd_write: (fd, list, count, done) => {
        if (fd > 2) return this.move(fd, list, count, done, undefined, (f, from, at) => this.write(f, from, at));
        let text = '', size = 0;
        for (let i = 0; i < count; i++) { const n = this.view.getUint32(list + i * 8 + 4, true); text += this.text(this.view.getUint32(list + i * 8, true), n); size += n; }
        console.log(text.trimEnd());
        this.view.setUint32(done, size, true);
      },
      fd_pwrite: (fd, list, count, at, done) => this.move(fd, list, count, done, Number(at), (f, from, at) => this.write(f, from, at)),
      fd_seek: (fd, by, from, out) => {
        const file = this.fd(fd), at = Number(by) + [0, file.at, file.node.size][from];
        if (!(at >= 0)) refuse(INVAL);
        file.at = at;
        this.view.setBigUint64(out, BigInt(at), true);
      },
      fd_sync: (fd) => { this.fd(fd); this.disk.save(true); },
      fd_readdir: (fd, out, room, cookie, done) => {
        const file = this.fd(fd), { bytes, view } = this;
        if (!file.node.children) refuse(NOTDIR);
        if (file.node.wait) refuse(AGAIN);
        if (!cookie) file.list = [...file.node.children]; // a copy, because C code deletes files while it lists them
        let at = 0;
        for (let i = Number(cookie); i < file.list.length && at < room; i++) {
          const [name, node] = file.list[i], text = new TextEncoder().encode(name), entry = new Uint8Array(24 + text.length), e = new DataView(entry.buffer);
          e.setBigUint64(0, BigInt(i + 1), true);
          e.setBigUint64(8, BigInt(node.id), true);
          e.setUint32(16, text.length, true);
          e.setUint8(20, node.children ? FOLDER : FILE);
          entry.set(text, 24);
          bytes.set(entry.subarray(0, room - at), out + at); // cut when it does not fit; C then reads this entry again
          at = Math.min(room, at + entry.length);
        }
        view.setUint32(done, at, true);
      },
      path_open: (fd, look, path, size, how, rights, more, flags, out) => {
        let [node, up, name] = this.at(fd, path, size);
        if (!node && !(how & CREATE)) refuse(NOENT);
        if (node && how & CREATE && how & EXCLUSIVE) refuse(EXIST);
        if (node && !node.children && how & DIRECTORY) refuse(NOTDIR);
        if (node?.children && how & (CREATE | TRUNCATE)) refuse(ISDIR);
        node ??= this.disk.make(this.inside(up, name), false);
        if (how & TRUNCATE && node.size) this.disk.resize(this.own(node), 0);
        if (node instanceof Node) node.open++;
        let free = 4;
        while (this.fds[free]) free++;
        this.fds[free] = { node, at: 0 };
        this.view.setUint32(out, free, true);
      },
      path_filestat_get: (fd, look, path, size, out) => this.stat(this.at(fd, path, size)[0] ?? refuse(NOENT), out),
      path_filestat_set_times: (fd, look, path, size) => { const [node] = this.at(fd, path, size); this.disk.touched(this.own(node ?? refuse(NOENT))); },
      path_create_directory: (fd, path, size) => { const [node, up, name] = this.at(fd, path, size); if (node) refuse(EXIST); this.disk.make(this.inside(up, name), true); },
      path_remove_directory: (fd, path, size) => {
        const [node] = this.at(fd, path, size);
        if (!node) refuse(NOENT);
        if (!node.children) refuse(NOTDIR);
        if (node.children.size) refuse(NOTEMPTY);
        this.disk.remove(this.own(node));
      },
      path_unlink_file: (fd, path, size) => {
        const [node] = this.at(fd, path, size);
        if (!node) refuse(NOENT);
        if (node.children) refuse(ISDIR);
        this.disk.remove(this.own(node));
      },
      path_rename: (fd, path, size, to, toPath, toSize) => {
        const [node] = this.at(fd, path, size), [there, up, name] = this.at(to, toPath, toSize);
        if (!node) refuse(NOENT);
        if (node.children || there?.children) refuse(ISDIR); // the library renames only files
        this.disk.rename(this.own(node), this.inside(up, name));
      },
    };
    for (const [name, f] of Object.entries(all)) all[name] = (...a) => { try { f(...a); return 0; } catch (e) { if (e.name === 'QuotaExceededError') return NOSPC; if (e.errno) return e.errno; throw new Broken(String(e?.stack ?? e)); } };
    return all;
  }
}

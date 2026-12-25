// Tests disk.js against a simple model, on simulated files that can lose power.
//
// The first part makes random calls. The files remember every write since the last flush. A power cut loses any of these writes, or keeps them only in
// part, and a killed tab loses none. The second part stops after every single write, truncate and flush. The result must then be the state of one moment,
// for all files together.
//
// usage: node disk.mjs [SECONDS] [FIRST_SEED] [1]      1: run only that seed
const { Disk } = await import(process.env.DISK || '../disk.js');

let seed = 0;
const random = (n) => { seed = (seed + 0x6d2b79f5) | 0; let t = Math.imul(seed ^ (seed >>> 15), 1 | seed); t ^= t + Math.imul(t ^ (t >>> 7), 61 | t); return ((t ^ (t >>> 14)) >>> 0) % n; };
class File { // behaves like a FileSystemSyncAccessHandle
  constructor() { Object.assign(this, { now: new Uint8Array(0), safe: new Uint8Array(0), waiting: [], left: Infinity }); }
  getSize() { return this.now.length; }
  read(to, { at }) { const part = this.now.subarray(at, at + to.length); to.set(part); return part.length; }
  static put(bytes, at, size, part) { // size: the new size, or -1 to write `part` at `at`
    const out = new Uint8Array(size >= 0 ? size : Math.max(bytes.length, at + part.length));
    out.set(bytes.subarray(0, out.length));
    if (part) out.set(part, at);
    return out;
  }
  do(...change) { this.waiting.push(change); this.now = File.put(this.now, ...change); }
  write(from, { at }) {
    const n = Math.min(from.length, this.left);
    this.left -= n;
    this.do(at, -1, from.slice(0, n));
    return n;
  }
  truncate(size) { if (size !== this.now.length) this.do(0, size, null); }
  flush() { this.safe = this.now; this.waiting = []; }
  cut() { // a power cut
    let bytes = this.safe;
    for (const [at, size, part] of this.waiting) {
      if (random(3) === 0) continue;
      bytes = File.put(bytes, at, size, part && random(4) === 0 ? part.subarray(0, random(part.length + 1)) : part);
    }
    this.now = this.safe = bytes;
    this.waiting = [];
    this.left = Infinity;
  }
}

const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
const failed = (why) => { throw new Error(why); };
function content(disk, node) { const out = new Uint8Array(node.size); if (disk.read(node, out, 0) !== node.size) failed('short read'); return out; }
function check(disk) { // no block may belong to two files, and none may be lost
  const owner = new Map(), take = (at, n, who) => { for (let i = at; i < at + n; i++) { if (owner.has(i) || i >= disk.used) failed(`block ${i}: ${owner.get(i)} and ${who}`); owner.set(i, who); } };
  const walk = (node) => { let room = 0; for (let i = 0; i < node.parts.length; i += 2) { take(node.parts[i], node.parts[i + 1], node.path); room += node.parts[i + 1] * 4096; } if (room !== node.room || (!node.children && node.size > room)) failed('room'); node.children?.forEach(walk); };
  walk(disk.root);
  for (const node of new Set(opened)) if (node.gone) walk(node);
  for (const [at, n] of disk.free) take(at, n, 'free');
  for (const [at, n] of disk.later) take(at, n, 'later');
  if (owner.size !== disk.used) failed(`${disk.used - owner.size} blocks are lost`);
}
const list = (disk) => { const all = new Map(), walk = (n) => { if (!n.children) all.set(n.path, n); n.children?.forEach(walk); }; walk(disk.root); return all; };

const total = { runs: 0, steps: 0, cuts: 0, kills: 0, full: 0, turns: 0, stops: 0 };
let opened = [];
function run() {
  const files = [new File(), new File(), new File()], names = ['a', 'b', 'f/c', 'f/d', 'f/g/e'];
  let disk = new Disk(files[0], files.slice(1)), model = new Map(); // path: bytes
  // What may be there after a power cut: for every name, its states since the last sync, with the synced one first. undefined means that the file does
  // not exist.
  let states = new Map(names.map((n) => [n, [undefined]])), moved = new Set();
  const note = (name) => { const v = model.get(name); states.get(name).push(v && v.slice()); }, synced = () => { moved.clear(); states = new Map(names.map((n) => [n, [model.get(n)?.slice()]])); };
  opened = [];
  Disk.LOG = random(2) ? 65536 : 0;
  disk.make('f', true);
  disk.make('f/g', true);
  disk.save(true);
  for (let step = 0, steps = 20 + random(300); step < steps; step++) {
    total.steps++;
    const name = names[random(names.length)], node = disk.find(name), bytes = model.get(name);
    try {
      switch (random(12)) {
        case 0: case 1: case 2: case 3: { // write
          const file = node ?? disk.make(name, false), had = bytes ?? new Uint8Array(0);
          const size = random([10, 300, 5000, 70000][random(4)]) + 1, at = random(3) ? had.length : random(had.length + 5000), part = new Uint8Array(size).fill(1 + random(255));
          if (!node) { model.set(name, had); note(name); }
          if (random(30) === 0) for (const f of files) f.left = random(80000);
          if (disk.write(file, part, at) !== size) failed('short write');
          model.set(name, File.put(had, at, -1, part));
          note(name);
          break;
        }
        case 4: if (node) { const size = random(3) ? random(bytes.length + 1) : random(bytes.length + 20000); disk.resize(node, size); model.set(name, File.put(bytes, 0, size, null)); note(name); } break;
        case 5: if (node) { disk.remove(node); model.delete(name); note(name); moved.add(name); } break;
        case 6: { const to = names[random(names.length)]; if (node && to !== name) { disk.rename(node, to); model.delete(name); model.set(to, bytes); note(name); note(to); moved.add(name).add(to); } break; }
        case 7: if (node) { node.open++; opened.push(node); } break;
        case 8: if (opened.length) disk.close(opened.splice(random(opened.length), 1)[0]); break;
        case 9: disk.save(false); break;
        case 10: disk.save(true); synced(); break;
        case 11: {
          const what = random(6);
          if (what > 1) break;
          if (what) { total.kills++; disk.save(false); } else { total.cuts++; for (const f of files) f.cut(); }
          const turn = disk.log.turn;
          opened = [];
          disk = new Disk(files[0], files.slice(1));
          if (what && disk.log.turn !== turn) failed('the log went back');
          const there = list(disk);
          for (const n of names) {
            const now = there.get(n) && content(disk, there.get(n));
            if (what ? !(now ? model.has(n) && same(now, model.get(n)) : !model.has(n)) : !allowed(states.get(n), now, moved.has(n))) failed(`${n} after ${what ? 'a kill' : 'a power cut'}: ${now?.length}, may be ${states.get(n).map((s) => s?.length)}`);
            if (now) model.set(n, now); else model.delete(n);
          }
          if (!disk.find('f/g')?.children) failed('a folder is gone');
          disk.save(true);
          synced();
        }
      }
    } catch (e) {
      if (e.name !== 'QuotaExceededError') throw e;
      total.full++;
      for (const f of files) f.left = Infinity;
      const now = disk.find(name);
      if (now) { const c = content(disk, now), old = model.get(name) ?? new Uint8Array(0); if (c.length < old.length) failed('a full disk took bytes'); model.set(name, c); note(name); }
      disk.save(true);
      synced();
    }
    check(disk);
    const now = disk.find(name), want = model.get(name);
    if (!now !== !want || (now && !same(content(disk, now), want))) failed(`${name}: ${now?.size} instead of ${want?.length}`);
  }
  total.turns += disk.log.turn;
  total.runs++;
}
// Whether a file may look like this after a power cut. If nothing has changed since the sync, it must be the same. Otherwise it must have the size of one of
// the states. If it was only written to, each byte that was there at the sync must be that of one of the states, unless it was cut off in the meantime.
function allowed(all, now, moved) {
  if (all.length === 1) return now ? !!all[0] && same(now, all[0]) : !all[0];
  if (!now) return all.some((s) => !s);
  if (!all.some((s) => s?.length === now.length)) return false;
  return moved || !all[0] || now.subarray(0, Math.min(...all.map((s) => s.length))).every((v, i) => !v || all.some((s) => s[i] === v));
}

// ---- A tab that is killed after any call to a file: the result must be the state of one moment, for all files ----
class Traced extends File {
  constructor(trace) { super(); this.trace = trace; }
  do(...change) { super.do(...change); this.trace.push([this, change]); }
  flush() { super.flush(); this.trace.push([this, null]); }
}
const text = (all) => JSON.stringify([...all].map(([n, b]) => [n, b.length, Buffer.from(b).toString('latin1')]).sort((a, b) => (a[0] < b[0] ? -1 : 1)));
function stops() {
  const trace = [], files = [new Traced(trace), new Traced(trace), new Traced(trace)], names = ['a', 'b', 'c', 'f/d'], disk = new Disk(files[0], files.slice(1)), kept = [];
  disk.make('f', true);
  disk.save(true);
  const all = () => new Map([...list(disk)].map(([n, node]) => [n, content(disk, node)]));
  const moments = [{ all: new Map(), end: trace.length }]; // the content after each call from C, and the length of the trace at that point
  let saved = 0;
  Disk.LOG = random(3) ? 65536 : 0;
  for (let step = 0, steps = 5 + random(40); step < steps; step++) {
    const name = names[random(names.length)], node = disk.find(name), sizes = [1, 100, 4096, 9000], op = { name };
    switch (random(9)) {
      case 0: case 1: case 2: { // overwrites or appends
        const at = node?.size && random(2) ? random(node.size) : (node?.size ?? 0) + (random(4) ? 0 : random(6000)), part = Uint8Array.from({ length: 1 + random(sizes[random(4)]) }, () => 1 + random(255));
        const file = node ?? disk.make(name, false);
        if (!node) moments.push({ all: all(), end: trace.length });
        disk.write(file, part, at);
        op.write = true;
        break;
      }
      case 3: if (node) { disk.resize(node, random(2) ? random(node.size + 1) : node.size + random(9000)); op.write = true; } break;
      case 4: if (node) disk.remove(node); break;
      case 5: if (node) disk.rename(node, names[random(names.length)]); break;
      case 6: if (node && random(2)) { node.open++; kept.push(node); } else if (kept.length) { const one = kept.pop(); if (one.gone) disk.write(one, new Uint8Array(50).fill(7), 0); disk.close(one); } break;
      case 7: disk.save(false); op.saved = true; break;
      case 8: disk.save(true); op.saved = true; break;
    }
    moments.push({ ...op, all: all(), end: trace.length });
  }
  for (const m of moments) m.text = text(m.all);
  const now = files.map(() => new Uint8Array(0));
  for (let p = 0; p <= trace.length; p++) {
    if (p && trace[p - 1][1]) { const i = files.indexOf(trace[p - 1][0]); now[i] = File.put(now[i], ...trace[p - 1][1]); }
    let last = moments.findIndex((m) => m.end >= p); // the call during which it stops, or the last one before
    while (moments[last + 1]?.end === p) last++;
    for (let i = saved; i <= last; i++) if (moments[i].saved && moments[i].end <= p) saved = i;
    const copies = now.map((bytes) => { const f = new File(); f.now = f.safe = bytes; return f; }), back = new Disk(copies[0], copies.slice(1));
    const there = new Map([...list(back)].map(([n, node]) => [n, content(back, node)])), is = text(there);
    let ok = false;
    for (let i = last; i >= saved && !ok; i--) ok = moments[i].text === is || (!!moments[i + 1]?.write && i + 1 <= last && partly(moments[i].all, moments[i + 1].all, there, moments[i + 1].name));
    if (!ok) failed(`stopped after call ${p} of ${trace.length}: ${[...there].map(([n, b]) => n + ' ' + b.length)} was never so, last ${last}, saved ${saved}`);
    total.stops++;
  }
}
// A single write that was interrupted: its first bytes are there, the others not yet.
function partly(before, after, there, name) {
  const a = before.get(name), b = after.get(name), t = there.get(name);
  if (!a || !b || t?.length !== a.length || there.size !== before.size) return false;
  for (const [n, bytes] of before) if (n !== name && !(there.has(n) && same(bytes, there.get(n)))) return false;
  let i = 0;
  while (i < t.length && t[i] === b[i]) i++;
  return same(t.subarray(i), a.subarray(i));
}

const [seconds, first, only] = process.argv.slice(2).map(Number), end = Date.now() + (seconds || 3) * 1000;
for (let s = first || 1; only ? s === first : Date.now() < end; s++) {
  seed = s;
  try { run(); opened = []; stops(); } catch (e) { console.log('seed', s, e); process.exit(1); }
}
console.log('disk:', Object.entries(total).map(([k, v]) => `${v} ${k}`).join(', '));

// Calls the C functions of sotto.wasm, and converts strings, arrays and structs. The layouts come from include/sotto.wasm32.json, which is generated from
// sotto.h. Runs in the Worker, or in Node for tests.
const ROOM = 1 << 17; // bytes for the arguments and results of one call; anything larger gets memory of its own
const camel = (name) => name.replace(/_(.)/g, (_, c) => c.toUpperCase());

export class Native {
  constructor({ memory, exports }, layout) {
    Object.assign(this, { memory, exports, layout, structs: {}, texts: new Map(), room: exports.malloc(ROOM), used: 0, large: [] });
  }
  get bytes() { const b = this.memory.buffer; return this.u8?.buffer === b ? this.u8 : (this.u8 = new Uint8Array(b)); }
  get view() { const b = this.memory.buffer; return this.dv?.buffer === b ? this.dv : (this.dv = new DataView(b)); }

  // ---- Reading ----
  peek(at) { const { bytes } = this; return at ? new TextDecoder().decode(bytes.slice(at, bytes.indexOf(0, at))) : ''; }
  peekPairs(at) { // name and value pairs with a NULL at the end, as in sotto_request
    const all = {}, { view } = this;
    for (; at && view.getUint32(at, true); at += 8) all[this.peek(view.getUint32(at, true))] = this.peek(view.getUint32(at + 4, true));
    return all;
  }
  // Returns the string at an address, and caches it. A string stays at its address until the source changes, which calls forget(), and many rows share the
  // same artist and album.
  text(at) {
    if (!at) return '';
    let text = this.texts.get(at);
    if (text === undefined) {
      text = this.peek(at);
      if (this.texts.size > 20000) this.texts.clear();
      this.texts.set(at, text);
    }
    return text;
  }
  forget() { this.texts.clear(); }
  numbers(at, count) { return new Uint32Array(this.memory.buffer, at, count).slice(); }
  shape(name) { return (this.structs[name] ??= this.reader(name)); }
  reader(name) {
    const { fields, size } = this.layout.structs[name];
    const read = Object.entries(fields).map(([field, [type, at, count]]) => {
      const one = this.typed(type, field), step = { u8: 1 }[type] ?? 4;
      return [camel(field), at, count ? (v, p) => Array.from({ length: count }, (_, i) => one(v, p + i * step)) : one];
    });
    return { size, read: (view, at) => { const out = {}; for (const [key, offset, one] of read) out[key] = one(view, at + offset); return out; } };
  }
  typed(type, field) {
    switch (type) {
      // All other int32 fields are booleans.
      case 'i32': return field === 'problem' || field === 'type' ? (v, p) => v.getInt32(p, true) : (v, p) => v.getInt32(p, true) !== 0;
      case 'u32': case 'pointer': return (v, p) => v.getUint32(p, true);
      case 'u64': return (v, p) => Number(v.getBigUint64(p, true));
      case 'i64': return (v, p) => Number(v.getBigInt64(p, true));
      case 'f32': return (v, p) => v.getFloat32(p, true);
      case 'f64': return (v, p) => v.getFloat64(p, true);
      case 'u8': return (v, p) => v.getUint8(p);
      case 'text': return (v, p) => this.text(v.getUint32(p, true));
      default: { const inner = this.shape(type); return (v, p) => inner.read(v, p); }
    }
  }
  struct(name, at) { return this.shape(name).read(this.view, at); }
  rows(name, at, count) { const { size, read } = this.shape(name), { view } = this; return Array.from({ length: count }, (_, i) => read(view, at + i * size)); }

  // ---- Passing arguments ----
  // Returns memory that is valid until the next done().
  take(size) {
    const at = this.room + this.used;
    if (this.used + size <= ROOM) { this.used += size + 7 & ~7; return at; }
    const own = this.exports.malloc(size);
    if (!own) throw new Error('no memory');
    this.large.push(own);
    return own;
  }
  put(value) { // value: a string or a typed array
    const bytes = typeof value === 'string' ? new TextEncoder().encode(value + '\0') : new Uint8Array(value.buffer, value.byteOffset, value.byteLength), at = this.take(bytes.length);
    this.bytes.set(bytes, at);
    return at;
  }
  pairs(list) { return list.length ? this.put(new Uint32Array([...list.map((t) => this.put(t)), 0])) : 0; }
  done() { this.used = 0; for (const at of this.large.splice(0)) this.exports.free(at); }

  // Calls a C function. Strings and typed arrays are copied into the memory first. Returns a number or a string.
  call(name, ...args) {
    const { gives, takes } = this.layout.calls[name];
    if (args.length !== takes.length) throw new TypeError(`${name} takes ${takes.length - 1}`);
    const out = this.exports[name](...args.map((a, i) => (typeof a === 'string' || ArrayBuffer.isView(a) ? this.put(a) : takes[i] === 'u64' ? BigInt(a) : Number(a ?? 0))));
    return gives === 'text' ? this.text(out) : gives === 'u32' || gives === 'pointer' ? out >>> 0 : out;
  }
}

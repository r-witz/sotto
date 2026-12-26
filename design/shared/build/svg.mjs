// Turns the small part of SVG that the icons use into layers of absolute lines and curves (M, L, C, Z).
// Flutter draws these layers without a package.

const round = n => String(+n.toFixed(3));
const attribute = (tag, name) => new RegExp('\\s' + name + '="([^"]*)"').exec(tag)?.[1];

// An elliptical arc as curves of at most a quarter turn (SVG 1.1, appendix F.6).
function arc(x1, y1, rx, ry, turn, large, sweep, x2, y2) {
  if (!rx || !ry) return [['L', x2, y2]];
  if (x1 === x2 && y1 === y2) return [];
  const phi = (turn * Math.PI) / 180, cos = Math.cos(phi), sin = Math.sin(phi);
  const dx = (x1 - x2) / 2, dy = (y1 - y2) / 2, x = cos * dx + sin * dy, y = cos * dy - sin * dx;
  const grow = Math.sqrt(Math.max(1, (x / rx) ** 2 + (y / ry) ** 2));
  rx = Math.abs(rx) * grow; ry = Math.abs(ry) * grow;
  const over = (rx * y) ** 2 + (ry * x) ** 2;
  const k = (large === sweep ? -1 : 1) * Math.sqrt(Math.max(0, ((rx * ry) ** 2 - over) / over));
  const cx = (k * rx * y) / ry, cy = (-k * ry * x) / rx;
  const mx = cos * cx - sin * cy + (x1 + x2) / 2, my = sin * cx + cos * cy + (y1 + y2) / 2;
  const from = Math.atan2((y - cy) / ry, (x - cx) / rx);
  let angle = Math.atan2((-y - cy) / ry, (-x - cx) / rx) - from;
  if (sweep && angle < 0) angle += 2 * Math.PI;
  if (!sweep && angle > 0) angle -= 2 * Math.PI;
  const count = Math.ceil(Math.abs(angle) / (Math.PI / 2) - 1e-9), step = angle / count;
  const pull = (4 / 3) * Math.tan(step / 4);
  const point = (a, along) => {
    const px = rx * (Math.cos(a) - along * Math.sin(a)), py = ry * (Math.sin(a) + along * Math.cos(a));
    return [cos * px - sin * py + mx, sin * px + cos * py + my];
  };
  const out = [];
  for (let i = 0; i < count; i++) {
    const a = from + i * step, b = a + step;
    out.push(['C', ...point(a, pull), ...point(b, -pull), ...(i === count - 1 ? [x2, y2] : point(b, 0))]);
  }
  return out;
}

const COUNT = { M: 2, L: 2, H: 1, V: 1, C: 6, S: 4, Q: 4, A: 7, Z: 0 };

function numbers(text, command) {
  if (command !== 'A') return [...text.matchAll(/[-+]?(?:\d*\.\d+|\d+)/g)].map(m => Number(m[0]));
  // The two flags of an arc may stand without a space between them and the next number.
  const one = /[\s,]*([-+]?(?:\d*\.\d+|\d+))/y, flag = /[\s,]*([01])/y, out = [];
  let at = 0;
  while (text.slice(at).trim()) {
    const rule = out.length % 7 === 3 || out.length % 7 === 4 ? flag : one;
    rule.lastIndex = at;
    const found = rule.exec(text);
    if (!found) throw new Error('bad arc: ' + text);
    out.push(Number(found[1]));
    at = rule.lastIndex;
  }
  return out;
}

export function absolute(d) {
  const out = [];
  let x = 0, y = 0, startX = 0, startY = 0, lastX = null, lastY = null;
  for (const [, letter, rest] of d.matchAll(/([a-z])([^a-z]*)/gi)) {
    const upper = letter.toUpperCase(), relative = letter !== upper, values = numbers(rest, upper), size = COUNT[upper];
    if (size === undefined || (size ? !values.length || values.length % size : values.length)) throw new Error('bad path: ' + d);
    for (let i = 0; i === 0 || i < values.length; i += size || 1) {
      const v = values.slice(i, i + size), ox = relative ? x : 0, oy = relative ? y : 0;
      const pairs = v.map((n, j) => n + (j % 2 ? oy : ox));
      let smoothX = null, smoothY = null;
      if (upper === 'Z') { out.push(['Z']); x = startX; y = startY; }
      else if (upper === 'H' || upper === 'V') {
        if (upper === 'H') x = v[0] + ox; else y = v[0] + oy;
        out.push(['L', x, y]);
      } else if (upper === 'A') {
        const tx = v[5] + ox, ty = v[6] + oy;
        out.push(...arc(x, y, ...v.slice(0, 5), tx, ty));
        x = tx; y = ty;
      } else if (upper === 'C' || upper === 'S') {
        const c = upper === 'C' ? pairs : [lastX === null ? x : 2 * x - lastX, lastY === null ? y : 2 * y - lastY, ...pairs];
        out.push(['C', ...c]);
        [, , smoothX, smoothY, x, y] = c;
      } else if (upper === 'Q') {
        const [qx, qy, tx, ty] = pairs, third = (from, to) => from + (2 * (to - from)) / 3;
        out.push(['C', third(x, qx), third(y, qy), third(tx, qx), third(ty, qy), tx, ty]);
        x = tx; y = ty;
      } else {
        const command = upper === 'M' && i === 0 ? 'M' : 'L';
        [x, y] = pairs;
        if (command === 'M') { startX = x; startY = y; }
        out.push([command, x, y]);
      }
      lastX = smoothX; lastY = smoothY;
    }
  }
  return out;
}

const move = (path, matrix) => path.map(([command, ...v]) => {
  if (!matrix) return [command, ...v];
  const [a, b, c, d, e, f] = matrix, out = [];
  for (let i = 0; i < v.length; i += 2) out.push(a * v[i] + c * v[i + 1] + e, b * v[i] + d * v[i + 1] + f);
  return [command, ...out];
});
const text = path => path.map(([command, ...v]) => [command, ...v.map(round)].join(' ')).join(' ');

function shape(tag) {
  const kind = /^<(\w+)/.exec(tag)[1], n = name => Number(attribute(tag, name) ?? 0);
  if (kind === 'path') return attribute(tag, 'd');
  if (kind === 'circle') {
    const r = n('r'), half = by => 'a' + r + ' ' + r + ' 0 1 0 ' + by + ' 0';
    return 'M' + (n('cx') - r) + ' ' + n('cy') + half(2 * r) + half(-2 * r) + 'z';
  }
  if (kind === 'rect') {
    const r = n('rx'), w = n('width') - 2 * r, h = n('height') - 2 * r, corner = (x, y) => 'a' + r + ' ' + r + ' 0 0 1 ' + x + ' ' + y;
    return 'M' + (n('x') + r) + ' ' + n('y') + 'h' + w + corner(r, r) + 'v' + h + corner(-r, r) + 'h' + -w + corner(-r, -r) + 'v' + -h + corner(r, -r) + 'z';
  }
  throw new Error('unknown shape: ' + tag);
}

// [{ path, fill, strokeWidth, evenOdd, opacity }], in the order of drawing. Strokes have round ends and corners.
export function layers(svg) {
  const groups = [], out = [];
  for (const [tag] of svg.matchAll(/<[^>]+>/g)) {
    if (tag.startsWith('</g')) { groups.pop(); continue; }
    if (/^<\/?svg/.test(tag)) continue;
    if (tag.startsWith('<g')) { groups.push(tag); continue; }
    const value = name => attribute(tag, name) ?? groups.map(g => attribute(g, name)).findLast(v => v !== undefined);
    const matrix = value('transform')?.match(/matrix\(([^)]+)\)/)?.[1].split(/[ ,]+/).map(Number);
    const layer = {
      path: text(move(absolute(shape(tag)), matrix)),
      fill: value('fill') === 'currentColor',
      strokeWidth: value('stroke') === 'currentColor' ? Number(value('stroke-width')) * (matrix ? matrix[0] : 1) : 0,
      evenOdd: value('fill-rule') === 'evenodd',
      opacity: Number(value('fill-opacity') ?? 1),
    };
    const last = out.at(-1);
    if (last && !last.fill && !layer.fill && last.strokeWidth === layer.strokeWidth) last.path += ' ' + layer.path;
    else out.push(layer);
  }
  return out;
}

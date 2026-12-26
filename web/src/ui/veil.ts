// Draws a cover with a blurred and darkened lower part, on which a name can be read. All of it is one picture, so that it costs nothing afterwards.
// The blur is done here, because WebKit has none for a canvas. A very small picture is enough for it.
import { layout } from '$/app/layout.svelte';
import { token } from '$/app/token';
import { tileBlurMask, tileShadeMask, wideTileBlurMask } from '$/shared/tokens';
import { moreShade, type Box } from './readable';

/** The width of the small picture, in pixels. */
const SMALL = 56;
/** The additional shade of a pale cover begins so far above the name, as a share of the height. */
const RISE = 0.2;

const canvasOf = () => document.createElement('canvas').getContext('2d', { willReadFrequently: true })!;
let small: CanvasRenderingContext2D | undefined, layer: CanvasRenderingContext2D | undefined;

/** A gradient from top to bottom. */
function gradient(context: CanvasRenderingContext2D, mask: number[][], height: number, colour: string): CanvasGradient {
  const result = context.createLinearGradient(0, 0, 0, height);
  for (const [at, opacity] of mask) result.addColorStop(at!, `rgb(${colour} / ${opacity})`);
  return result;
}

/** One cover fills the place; four share it. */
function put(context: CanvasRenderingContext2D, covers: readonly ImageBitmap[], x: number, y: number, width: number, height: number): void {
  if (covers.length < 4) {
    const [cover] = covers, side = Math.max(width, height);
    if (!cover) return;
    const part = cover.width / side;
    context.drawImage(cover, (side - width) / 2 * part, (side - height) / 2 * part, width * part, height * part, x, y, width, height);
  } else covers.forEach((cover, i) => context.drawImage(cover, x + (i % 2) * width / 2, y + (i >> 1) * height / 2, width / 2, height / 2));
}

/** Blurs along rows or columns. `next`: the distance to the next pixel, `line`: to the next line, both in numbers. */
function blur(from: Float32Array, to: Float32Array, count: number, lines: number, next: number, line: number, weights: number[]): void {
  for (let l = 0; l < lines; l++) for (let i = 0; i < count; i++) for (let colour = 0; colour < 4; colour++) {
    let sum = 0;
    for (let k = Math.max(-i, 1 - weights.length), end = Math.min(count - 1 - i, weights.length - 1); k <= end; k++) sum += from[l * line + (i + k) * next + colour]! * weights[Math.abs(k)]!;
    to[l * line + i * next + colour] = sum;
  }
}

/** width, height: in CSS pixels. texts: where the name stands, and the small line under it. */
export function veil(canvas: HTMLCanvasElement, covers: readonly ImageBitmap[], width: number, height: number, texts: Box[]): void {
  const context = canvas.getContext('2d', { willReadFrequently: true })!, { density } = layout, wide = width > height * 1.2;
  const [w, h] = [canvas.width = Math.round(width * density), canvas.height = Math.round(height * density)];
  context.imageSmoothingQuality = 'high';
  put(context, covers, 0, 0, w, h);

  // The small picture has an empty edge, into which the blur can spread, as in a browser.
  const sigma = parseFloat(token('--tile-blur')), edge = 2 * sigma, over = Number(token('--tile-blur-overhang')), scale = SMALL / (width + 2 * edge), rows = Math.round((height + 2 * edge) * scale);
  small ??= canvasOf();
  small.canvas.width = SMALL;
  small.canvas.height = rows;
  small.imageSmoothingQuality = 'high';
  put(small, covers, (edge - width * over) * scale, (edge - height * over) * scale, width * (1 + 2 * over) * scale, height * (1 + 2 * over) * scale);
  const picture = small.getImageData(0, 0, SMALL, rows), { data } = picture, saturation = Number(token('--tile-saturation'));
  let one = new Float32Array(data.length), two = new Float32Array(data.length);
  for (let i = 0; i < data.length; i += 4) {
    const left = data[i + 3]! / 255;
    for (let c = 0; c < 3; c++) one[i + c] = data[i + c]! * left;
    one[i + 3] = data[i + 3]!;
  }
  const weights = Array.from({ length: Math.ceil(3 * sigma * scale) + 1 }, (_, k) => Math.exp(-(k * k) / (2 * (sigma * scale) ** 2)));
  const all = weights.reduce((sum, weight, k) => sum + (k ? 2 : 1) * weight, 0), even = weights.map((weight) => weight / all);
  blur(one, two, SMALL, rows, 4, SMALL * 4, even);
  blur(two, one, rows, SMALL, SMALL * 4, 4, even);
  for (let i = 0; i < data.length; i += 4) {
    const left = one[i + 3]! / 255 || 1, [r, g, b] = [one[i]! / left, one[i + 1]! / left, one[i + 2]! / left], grey = 0.213 * r! + 0.715 * g! + 0.072 * b!;
    [r, g, b].forEach((value, c) => { data[i + c] = grey + saturation * (value! - grey); });
    data[i + 3] = one[i + 3]!;
  }
  small.putImageData(picture, 0, 0);

  // The veil: blurred, darker towards the bottom, and not there at the top.
  layer ??= canvasOf();
  layer.canvas.width = w;
  layer.canvas.height = h;
  layer.imageSmoothingQuality = 'high';
  layer.drawImage(small.canvas, -edge * density, -edge * density, w + 2 * edge * density, h + 2 * edge * density);
  layer.fillStyle = gradient(layer, tileShadeMask, h, '8 8 10');
  layer.fillRect(0, 0, w, h);
  layer.globalCompositeOperation = 'destination-in';
  layer.fillStyle = gradient(layer, wide ? wideTileBlurMask : tileBlurMask, h, '0 0 0');
  layer.fillRect(0, 0, w, h);
  context.drawImage(layer.canvas, 0, 0);

  const finished = context.getImageData(0, 0, w, h).data;
  const more = moreShade((across, down) => finished.subarray((Math.floor(down * h) * w + Math.floor(across * w)) * 4), texts);
  if (!more) return;
  context.fillStyle = gradient(context, [[Math.max(0, texts[0]!.top - RISE), 0], [texts[0]!.top, more]], h, '8 8 10');
  context.fillRect(0, 0, w, h);
}

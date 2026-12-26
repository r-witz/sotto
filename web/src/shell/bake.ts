// Draws the light of a cover, its fade and the grain into one picture.
import type { Look } from 'sotto';
import grainFile from '$/shared/grain.png';

export interface Light { width: number; height: number; light: boolean; phone: boolean; strong: boolean }

/** Larger than the window, so that the edges of the blur stay outside. */
const ENLARGED = 1.28;
const GRAIN = 0.13;

const grain = new Image();
grain.src = grainFile;
/** Resolves when the grain can be drawn. */
export const grainReady = grain.decode().catch(() => {});

/** How the light fades from top to bottom: the place and how much is left. */
function fade({ phone, strong }: Light): [number, number][] {
  if (!phone) return [[0, 1], [0.34, 0.72], [0.86, 0]];
  return strong ? [[0, 1], [0.3, 1], [0.72, 0]] : [[0, 1], [0.34, 0.6], [0.7, 0]];
}

export function bake(canvas: HTMLCanvasElement, look: Look, how: Light): void {
  const { width, height, light, strong } = how;
  canvas.width = width;
  canvas.height = height;
  const context = canvas.getContext('2d')!;
  // First only the light, with its fade.
  const side = Math.max(width, height) * ENLARGED;
  context.imageSmoothingQuality = 'high';
  context.globalAlpha = look.opacity * (strong ? 1 : light ? 0.86 : 0.62);
  const top = (height - side / ENLARGED) * 0.4; // a little above the middle of the cover
  context.drawImage(look.backdrop, (width - side) / 2, height / 2 + (top - height / 2) * ENLARGED, side, side);
  context.globalAlpha = 1;
  const mask = context.createLinearGradient(0, 0, 0, height);
  for (const [at, left] of fade(how)) mask.addColorStop(at, `rgb(0 0 0 / ${left})`);
  context.globalCompositeOperation = 'destination-in';
  context.fillStyle = mask;
  context.fillRect(0, 0, width, height);
  // Then the page below it, and the grain over both.
  context.globalCompositeOperation = 'destination-over';
  context.fillStyle = getComputedStyle(document.documentElement).getPropertyValue('--page');
  context.fillRect(0, 0, width, height);
  if (!grain.complete || !grain.naturalWidth) return;
  context.globalCompositeOperation = 'overlay';
  context.globalAlpha = GRAIN;
  context.fillStyle = context.createPattern(grain, 'repeat')!;
  context.fillRect(0, 0, width, height);
}

// Draws the light of a cover, its fade and the grain into one picture.
import type { Look } from 'sotto';
import { token } from '$/app/token';
import { backdropDesktopMask, backdropLibraryPhoneMask, backdropPagePhoneMask } from '$/shared/tokens';
import grainFile from '$/shared/grain.png';

export interface Light {
  width: number;
  height: number;
  light: boolean;
  phone: boolean;
  /** Behind a page about this cover, behind any other page, where the light is weaker, or behind the large player, which it fills. */
  place: 'page' | 'library' | 'player';
}

/** Larger than the window, so that the edges of the blur stay outside. */
const ENLARGED = 1.28;
const GRAIN = 0.13;

const grain = new Image();
grain.src = grainFile;
/** Resolves when the grain can be drawn. */
export const grainReady = grain.decode().catch(() => {});

/** How the light fades from top to bottom: the place and how much is left. */
const fade = ({ phone, place }: Light) => (!phone ? backdropDesktopMask : place === 'page' ? backdropPagePhoneMask : backdropLibraryPhoneMask);

/** Darkens the corners of the large player, or lightens them. */
function vignette(context: CanvasRenderingContext2D, page: string, width: number, height: number): void {
  const round = context.createRadialGradient(0, 0, 0.38, 0, 0, 1.3);
  round.addColorStop(0, page + '00');
  round.addColorStop(1, page);
  context.save();
  context.translate(width / 2, height * 0.4);
  context.scale(width * 1.2, height * 0.78);
  context.globalAlpha = Number(token('--now-vignette-opacity'));
  context.fillStyle = round;
  context.fillRect(-1, -1, 2, 2);
  context.restore();
}

export function bake(canvas: HTMLCanvasElement, look: Look, how: Light): void {
  const { width, height, light, place } = how, page = token('--page');
  canvas.width = width;
  canvas.height = height;
  const context = canvas.getContext('2d')!;
  // First only the light, with its fade.
  const side = Math.max(width, height) * ENLARGED;
  context.imageSmoothingQuality = 'high';
  context.globalAlpha = look.opacity * (place !== 'library' ? 1 : light ? 0.86 : 0.62);
  const top = (height - side / ENLARGED) * 0.4; // a little above the middle of the cover
  context.drawImage(look.backdrop, (width - side) / 2, height / 2 + (top - height / 2) * ENLARGED, side, side);
  context.globalAlpha = 1;
  if (place !== 'player') {
    const mask = context.createLinearGradient(0, 0, 0, height);
    for (const [at, left] of fade(how)) mask.addColorStop(at!, `rgb(0 0 0 / ${left})`);
    context.globalCompositeOperation = 'destination-in';
    context.fillStyle = mask;
    context.fillRect(0, 0, width, height);
  }
  // Then the page below it, and the grain over both.
  context.globalCompositeOperation = 'destination-over';
  context.fillStyle = page;
  context.fillRect(0, 0, width, height);
  context.globalCompositeOperation = 'source-over';
  if (place === 'player') vignette(context, page, width, height);
  if (!grain.complete || !grain.naturalWidth) return;
  context.globalCompositeOperation = 'overlay';
  context.globalAlpha = GRAIN;
  context.fillStyle = context.createPattern(grain, 'repeat')!;
  context.fillRect(0, 0, width, height);
}

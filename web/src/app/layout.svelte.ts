// What the width of the window means for the layout.
import { narrowMax, phoneMax, type Columns } from '$/shared/tokens';
import { media } from './media.svelte';

const phone = media(`(max-width: ${phoneMax}px)`);
const narrow = media(`(max-width: ${narrowMax}px)`);
const still = media('(prefers-reduced-motion: reduce)');

export const layout = {
  get phone(): boolean { return phone(); },
  /** A sidebar with icons only. */
  get narrow(): boolean { return narrow(); },
  get reducedMotion(): boolean { return still(); },
  /** Physical pixels in one CSS pixel. */
  get density(): number { return pixels; },
  /** A size from shared/tokens.ts, for the width that the window has now. */
  size([onPhone, onNarrow, onWide]: readonly number[]): number { return (phone() ? onPhone : narrow() ? onNarrow : onWide)!; },
};

// Pictures are asked for in physical pixels. Zooming the page changes how many there are.
let pixels = $state.raw(devicePixelRatio);
(function follow() {
  matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener('change', () => { pixels = devicePixelRatio; follow(); }, { once: true });
})();

/** How many columns fit next to each other in so many px. */
export function columnsIn({ phone: onPhone, least, steps }: Columns, width: number, gap: number): number {
  if (phone()) return onPhone;
  if (least) return Math.max(1, Math.floor((width + gap) / (least + gap)));
  return steps?.find(([from]) => width >= from!)?.[1] ?? 1;
}

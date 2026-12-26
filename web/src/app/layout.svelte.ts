// What the width of the window means for the layout.
import { MediaQuery } from 'svelte/reactivity';
import { narrowMax, phoneMax, type Columns } from '$/shared/tokens';

const phone = new MediaQuery(`(max-width: ${phoneMax}px)`);
const narrow = new MediaQuery(`(max-width: ${narrowMax}px)`);
const still = new MediaQuery('(prefers-reduced-motion: reduce)');

export const layout = {
  get phone(): boolean { return phone.current; },
  /** A sidebar with icons only. */
  get narrow(): boolean { return narrow.current; },
  get reducedMotion(): boolean { return still.current; },
  /** Physical pixels in one CSS pixel. */
  get density(): number { return pixels; },
  /** A size from shared/tokens.ts, for the width that the window has now. */
  size([onPhone, onNarrow, onWide]: readonly number[]): number { return (phone.current ? onPhone : narrow.current ? onNarrow : onWide)!; },
};

// Pictures are asked for in physical pixels. Zooming the page changes how many there are.
let pixels = $state(devicePixelRatio);
(function follow() {
  matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener('change', () => { pixels = devicePixelRatio; follow(); }, { once: true });
})();

/** How many columns fit next to each other in so many px. */
export function columnsIn({ phone: onPhone, least, steps }: Columns, width: number, gap: number): number {
  if (phone.current) return onPhone;
  if (least) return Math.max(1, Math.floor((width + gap) / (least + gap)));
  return steps?.find(([from]) => width >= from!)?.[1] ?? 1;
}

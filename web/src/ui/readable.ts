// How much darker than in the mockup a pale cover has to be behind a name, so that white text can be read on it.
// The rule and the cases that test it are the same in all apps: design/shared/README.md, "Names on covers".

/** The most luminance behind the name (white, 3.5 to 1) and behind the small line under it (white of 86%, 4.5 to 1). */
const ALLOWED = [0.25, 0.144];
/** More than this would make the lower edge darker than 80%. */
const MOST = 0.44;
/** The ground of a text is looked at in so many places. */
const ACROSS = 24, DOWN = 12;

/** The place of a text, as shares of the height of the tile. */
export interface Box { top: number; bottom: number }
type Colour = ArrayLike<number>;

function luminance(colour: Colour): number {
  const [r, g, b] = [0, 1, 2].map((c) => { const part = colour[c]! / 255; return part <= 0.04045 ? part / 12.92 : ((part + 0.055) / 1.055) ** 2.4; });
  return 0.2126 * r! + 0.7152 * g! + 0.0722 * b!;
}

/** The opacity of the additional shade: 0 for most covers. `painted` gives the colour of the tile at a place between 0 and 1; the first text is the name. */
export function moreShade(painted: (across: number, down: number) => Colour, texts: Box[]): number {
  return Math.min(MOST, Math.max(0, ...texts.map(({ top, bottom }, i) => {
    const ground = Array.from({ length: ACROSS * DOWN }, (_, n) => luminance(painted((n % ACROSS + 0.5) / ACROSS, top + (bottom - top) * (Math.floor(n / ACROSS) + 0.5) / DOWN)));
    const bright = ground.sort((a, b) => a - b)[Math.floor(ground.length * 0.9)]!; // the mean would miss a white patch behind one word
    return 1 - Math.sqrt(ALLOWED[i]! / bright);
  })));
}

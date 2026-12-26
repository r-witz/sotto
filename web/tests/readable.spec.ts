// Names on covers can be read, whatever the cover is. The cases are the same for all apps.
import { readFileSync } from 'node:fs';
import { expect, test } from '@playwright/test';
import { tileBlurMask, tileShadeMask, wideTileBlurMask } from '../src/shared/tokens.ts';
import { moreShade } from '../src/ui/readable.ts';

const cases = JSON.parse(readFileSync(new URL('../src/shared/names-on-covers.json', import.meta.url), 'utf8')) as number[][];

/** The opacity of a gradient at a place between 0 and 1. */
function opacity(stops: number[][], place: number): number {
  const next = stops.findIndex(([at]) => at! > place), [to, b] = stops.at(next)!, [from, a] = stops[next - 1] ?? [0, b];
  return next < 0 ? b! : a! + (b! - a!) * (place - from!) / (to! - from!);
}

/** A tile as the mockup has it, of a cover of one grey. */
function veiled(grey: number, down: number, wide: boolean): number[] {
  const shade = opacity(tileShadeMask, down) * opacity(wide ? wideTileBlurMask : tileBlurMask, down);
  return [8, 8, 10].map((dark) => grey * (1 - shade) + dark * shade);
}

for (const [width, height, top, bottom, smallTop, smallBottom, grey, share, more] of cases as [number, number, number, number, number, number, number, number, number][]) {
  test(`a cover of ${width} x ${height} with the name at ${top} to ${bottom}, ${share * 100}% of it ${grey}`, () => {
    const texts = [[top, bottom], [smallTop, smallBottom]].filter(([, end]) => end).map(([from, to]) => ({ top: from! / height, bottom: to! / height }));
    const painted = (across: number, down: number) => veiled(across < share ? grey : 0, down, width > height * 1.2);
    expect(Math.abs(moreShade(painted, texts) - more)).toBeLessThan(0.005);
  });
}

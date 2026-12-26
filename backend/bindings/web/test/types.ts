// Checks that a page can be written with the types of sotto.d.ts. This file is only compiled, never run:
//
//     tsc --noEmit --strict --target esnext --module esnext --moduleResolution bundler --lib esnext,dom,dom.iterable types.ts
import { Kind, Problem, Sort, Sotto, SottoError, pick, showPlaying } from '../sotto.js';

const sotto = await Sotto.open({ sound: { onopen(context, node) { node.connect(new AnalyserNode(context)); } } });
const albums = await sotto.list(Kind.ALBUM, { sort: Sort.YEAR }), title: string | undefined = albums.row(0)?.title;
const picture: ImageBitmap | null = await sotto.cover(1, 64, { signal: new AbortController().signal });
const letters: string[] = (await sotto.marks(albums, Sort.NAME)).map((m) => String.fromCodePoint(m.value));
const end: () => void = showPlaying(sotto, { side: 256 });
const mixed = await sotto.pins(), subtitle: string | undefined = mixed.row(0)?.subtitle;
// @ts-expect-error an artist has a name, not a title
(await sotto.list(Kind.ARTIST)).row(0)?.title;
const off: () => void = sotto.on('track', (e) => sotto.rows(Kind.TRACK, Uint32Array.of(e.id)).then(([track]) => track.artistName));
sotto.on('output', (state) => state === 'blocked');
const folder = await pick();
if (folder) await sotto.addFolder(folder).catch((e: unknown) => e instanceof SottoError && e.problem === Problem.NOT_FOUND);
export { end, letters, title, subtitle, off, picture };

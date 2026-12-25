// One clock for the page, its Worker and the audio thread. It counts milliseconds steadily, even when somebody changes the time of day.
//
// performance.now() is steady too, but it starts at different moments in the page and in the Worker. timeOrigin says when that was. Both read it only
// once, when the Worker is created, so a later change of the time of day cannot make them disagree.
export function clock() { const from = performance.timeOrigin; return () => from + performance.now(); }
export const now = clock(); // for the Worker, which starts with this module

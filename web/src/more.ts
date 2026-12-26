// What the app loads after its start: what most days nobody needs, and what nobody needs in the first second. It is one file, because each file of its own would
// cost half a kilobyte more, and all of them are fetched soon after the start anyway.
export { tell, watch } from './app/problems';
export { choosePins, edit } from './pages/home/edit';
export { default as artist } from './pages/artist';
export { default as playlist } from './pages/playlist';
export { default as search } from './pages/search/page';
export { decade, genre } from './pages/search/shelf';
export { default as Dialog } from './ui/Dialog.svelte';
export { default as Menu } from './ui/Menu.svelte';
export { LargePlayer, Panel } from './player/large';
export { choose, Drop, FolderNotice, openSignIn, settings, Welcome } from './sources';

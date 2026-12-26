import { page } from '$/app/page';
import { homeTitle } from '$/shared/texts';
import { loadHome, type HomeData } from './data';
import Component from './Home.svelte';

export const homeEvents = ['library', 'source', 'home', 'playlists', 'likes', 'scan'] as const;

export default page<HomeData>({ component: Component, within: '/', refresh: homeEvents, load: (_, old) => loadHome(old), title: () => homeTitle });

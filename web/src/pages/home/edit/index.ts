import { page } from '$/app/page';
import { homeTitle } from '$/shared/texts';
import { loadHome, type HomeData } from '../data';
import { homeEvents } from '../page';
import Component from './EditHome.svelte';

export { choosePins } from './choose';
export const edit = page<HomeData>({ component: Component, within: '/', refresh: homeEvents, load: (_, old) => loadHome(old), title: () => homeTitle });

import { Kind, type DownloadState, type SourceState } from 'sotto';
import { page } from '$/app/page';
import { library } from '$/backend/library.svelte';
import { navSettings } from '$/shared/texts';
import { places } from './places';
import Component from './Settings.svelte';

export interface SettingsData {
  /** Who is signed in to each of the places. */
  known: (SourceState | null)[];
  /** How many tracks there are. */
  tracks: number;
  downloads: DownloadState;
  equaliser: number[];
}

export default page<SettingsData>({
  component: Component,
  within: '/settings',
  refresh: ['source', 'library', 'downloads'],
  async load() {
    const { api } = library;
    const [known, { count }, downloads, equaliser] = await Promise.all([
      Promise.all(places.map(({ type }) => api.known(type))), api.list(Kind.TRACK, { first: 0 }), api.downloadState(Kind.EVERYTHING, 0), api.equaliser(),
    ]);
    return { known, tracks: count, downloads, equaliser };
  },
  title: () => navSettings,
});

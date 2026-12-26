import { Kind, Sort, type Album } from 'sotto';
import { page } from '$/app/page';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import { navAlbums } from '$/shared/texts';
import Component from './Albums.svelte';
import { Tools } from './tools.svelte';

export const tools = new Tools(Sort.ADDED);

export default page<Rows<Album>>({
  component: Component,
  within: '/albums',
  refresh: ['library', 'source', 'downloads'],
  async load(_, old) {
    return new Rows(await library.api.list(Kind.ALBUM, tools.wanted)).inPlaceOf(old);
  },
  title: () => navAlbums,
});

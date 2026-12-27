// The places that music can come from, and how to get to each.
import { Source } from 'sotto';
import { sourceName } from '$/app/names';
import type { IconName } from '$/shared/icons';
import { library } from '$/backend/library.svelte';
import { signInTitle } from '$/shared/texts';
import { openDialog } from '$/ui/overlay.svelte';
import SignIn from './SignIn.svelte';

export const places: { type: Source; icon: IconName }[] = [
  { type: Source.LOCAL, icon: 'folder' }, { type: Source.PLEX, icon: 'plex' }, { type: Source.NAVIDROME, icon: 'navidrome' }, { type: Source.JELLYFIN, icon: 'jellyfin' },
  { type: Source.HIFI, icon: 'cloud' },
];

/** An address as people say it. */
export const short = (address: string): string => address.replace(/^https?:\/\//, '');

export function openSignIn(type: Source): void {
  const { source } = library, known = source.type === type;
  openDialog(SignIn, signInTitle(sourceName(type)), { small: true, data: { type, address: known ? short(source.address) : '', user: known ? source.user : '' } });
}

/** Changes to another place, and signs in first where that is needed. */
export async function use(type: Source): Promise<void> {
  const { api } = library;
  if (type === Source.LOCAL) await api.useFiles();
  else if (await api.known(type)) await api.useServer(type);
  else openSignIn(type);
}

<script lang="ts">
// The bottom of a phone: the small player and the three tabs.
import type { IconName } from '$/shared/icons';
import { href, router } from '$/app/router.svelte';
import MiniPlayer from '$/player/MiniPlayer.svelte';
import * as text from '$/shared/texts';
import Icon from '$/ui/Icon.svelte';

const tabs: { path: string; icon: IconName; name: string; holds: string[] }[] = [
  { path: '/', icon: 'home', name: text.navHome, holds: ['/', '/settings'] },
  { path: '/albums', icon: 'library', name: text.navLibrary, holds: ['/albums', '/artists', '/playlists'] },
  { path: '/search', icon: 'search', name: text.navSearch, holds: ['/search'] },
];
</script>

<div class="dock">
  <MiniPlayer />
  <nav aria-label={text.navMain}>
    {#each tabs as { path, icon, name, holds } (path)}
      {const on = $derived(holds.includes(router.shown?.page.within ?? ''))}
      <a class={{ on }} href={href(path)} aria-current={on ? 'page' : undefined}><Icon name={icon} />{name}</a>
    {/each}
  </nav>
</div>

<style>
  .dock { position: fixed; z-index: 20; left: 0; right: 0; bottom: 0; }
  /* As high as with the small player, so that the tabs can be read without it too. */
  .dock::before { content: ""; position: absolute; inset: auto 0 0; height: calc(26px + var(--bar) + var(--bar-bottom) + var(--tab-bar) + var(--safe-bottom)); background: var(--page); -webkit-mask: var(--mask-dock); mask: var(--mask-dock); pointer-events: none; }
  nav { position: relative; display: flex; height: calc(var(--tab-bar) + var(--safe-bottom)); padding: 0 12px var(--safe-bottom); }
  a { flex: 1; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 2px; font: var(--type-nav-item); color: var(--text3); }
  a :global(svg) { width: var(--nav-icon); height: var(--nav-icon); }
  .on { color: var(--text); font: var(--type-nav-item-on); }
  .on > :global(svg) { color: var(--at); }
</style>

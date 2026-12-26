<script lang="ts">
// The left side of a wide window. A narrower one shows only the icons.
import { Kind, type Playlist } from 'sotto';
import type { IconName } from '$/shared/icons';
import { playlistTitle } from '$/app/names';
import { href, router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { Rows } from '$/backend/rows.svelte';
import { openPlaylistMenu } from '$/menus/album';
import * as text from '$/shared/texts';
import { navPlaylistCover } from '$/shared/tokens';
import Icon from '$/ui/Icon.svelte';
import PlaylistCover from '$/ui/PlaylistCover.svelte';

const links: { path: string; icon: IconName; name: string }[] = [
  { path: '/', icon: 'home', name: text.navHome },
  { path: '/albums', icon: 'album', name: text.navAlbums },
  { path: '/artists', icon: 'artist', name: text.navArtists },
];
/** Editing Home is still Home. */
const path = $derived(router.shown?.path === '/home/edit' ? '/' : router.shown?.path);

let playlists = $state.raw<Rows<Playlist> | null>(null);
const read = async () => { playlists = new Rows(await library.api.list(Kind.PLAYLIST)); };
void read();
$effect(() => library.onChange(['source', 'library', 'playlists', 'likes'], read));
</script>

{#snippet link(to: string, icon: IconName, name: string, on = path === to, narrow = false)}
  <a class={['link', { on, narrow }]} href={href(to)} title={name} aria-current={on ? 'page' : undefined}><Icon name={icon} /><span>{name}</span></a>
{/snippet}

<nav class="side" aria-label={text.navMain}>
  <svg class="logo" role="img" aria-label={text.appName}><use href="#i-wordmark" /></svg>
  <a class="find" href={href('/search')} aria-label={text.navSearch}><Icon name="search" /><span>{text.navSearch}</span><kbd aria-hidden="true">/</kbd></a>
  {#each links as { path: to, icon, name } (to)}{@render link(to, icon, name)}{/each}
  <!-- The narrow bar has no room for the playlists themselves. -->
  {@render link('/playlists', 'list', text.navPlaylists, path === '/playlists' || path?.startsWith('/playlist/'), true)}
  <h2>{text.navPlaylists}</h2>
  <ul>
    {#each { length: playlists?.count ?? 0 }, i}
      {const playlist = $derived(playlists!.at(i))}
      {#if playlist}
        <li>
          <a
            class={['link', 'playlist', { on: path === '/playlist/' + playlist.id }]} href={href('/playlist/' + playlist.id)} aria-current={path === '/playlist/' + playlist.id ? 'page' : undefined}
            oncontextmenu={(event) => { event.preventDefault(); void openPlaylistMenu({ x: event.clientX, y: event.clientY }, playlist); }}
          >
            <span class="art"><PlaylistCover {playlist} size={navPlaylistCover} /></span><span class="cut">{playlistTitle(playlist)}</span>
          </a>
        </li>
      {/if}
    {/each}
  </ul>
  <span class="space"></span>
  {#if library.offline}{@render link('/settings', 'cloud-off', text.problemNoConnection, false)}{/if}
  {@render link('/settings', 'settings', text.navSettings)}
</nav>

<style>
  .side { display: flex; flex-direction: column; min-height: 0; padding: 24px 12px 16px 16px; overflow: hidden auto; scrollbar-width: none; }
  .logo { width: var(--logo-width); height: var(--logo-height); margin: 0 8px 22px; }
  .find {
    height: var(--field); margin-bottom: 14px; padding: 0 10px; border-radius: var(--field-radius); display: flex; align-items: center; gap: 9px; flex: none; color: var(--text3);
    background: var(--card); box-shadow: var(--shadow-card);
  }
  .find :global(svg) { width: var(--field-icon); height: var(--field-icon); }
  .find span { flex: 1; padding-left: 2px; }
  kbd { font: var(--type-key); }
  .link { height: var(--nav-item); padding: 0 10px; border-radius: var(--nav-item-radius); display: flex; align-items: center; gap: 11px; flex: none; color: var(--text2); font: var(--type-nav-item); }
  .link > :global(svg) { width: var(--nav-icon); height: var(--nav-icon); }
  .narrow { display: none; }
  .playlist { height: var(--nav-playlist); font: var(--type-nav-playlist); }
  .on { background: var(--nav-on); box-shadow: var(--shadow-nav-on); color: var(--text); font: var(--type-nav-item-on); }
  .on > :global(svg) { color: var(--at); }
  h2 { font: var(--type-nav-heading); color: var(--text3); margin: 22px 10px 6px; }
  .art { width: var(--nav-playlist-cover); height: var(--nav-playlist-cover); border-radius: var(--nav-playlist-cover-radius); overflow: hidden; flex: none; }
  .space { flex: 1; min-height: 16px; }
  @media (hover: hover) { .link:hover { color: var(--text); } }
  @media (max-width: 1040px) {
    .side { padding: 20px 12px; align-items: center; }
    .logo, h2, ul, .link span, .find span, kbd { display: none; }
    .find { width: 44px; height: 40px; padding: 0; justify-content: center; }
    .link { width: 44px; padding: 0; justify-content: center; }
    .narrow { display: flex; }
  }
</style>

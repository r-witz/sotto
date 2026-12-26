<script lang="ts">
// What the user pinned and played last, then a few sections. Before anything was pinned or played: a way into the library.
import { Kind, MOST_PINS } from 'sotto';
import { href, router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { albumArtist, albumTitle } from '$/app/names';
import * as text from '$/shared/texts';
import AddTile from '$/ui/AddTile.svelte';
import ItemTile from '$/ui/ItemTile.svelte';
import Section from '$/ui/Section.svelte';
import VeiledTile from '$/ui/VeiledTile.svelte';
import { openAlbumMenu } from '$/menus/album';
import LibraryEmpty from '../LibraryEmpty.svelte';
import Board from './Board.svelte';
import HomeHead from './HomeHead.svelte';
import HomeShelf from './HomeShelf.svelte';
import { board, type HomeData } from './data';
import { more } from '$/app/more.svelte';

let { data }: { data: HomeData } = $props();
const { pins, few, recent } = $derived(board(data, player.track?.album));
const choose = async () => (await more.load()).choosePins();
</script>

<HomeHead onedit={data.begins ? undefined : () => router.go('/home/edit')} />
{#if library.firstScan || (data.begins && !data.first.length)}
  <LibraryEmpty />
{:else}
  <Board title={pins.length ? text.homePinned : few.length ? text.homeRecent : text.homeFromYourLibrary} {recent}>
    {#snippet tiles(width, columns)}
      {#if !pins.length && !few.length}
        <div role="listitem"><AddTile icon="shuffle" text={text.homeShuffleAll} main onclick={() => player.shuffle(Kind.EVERYTHING, 0)} /></div>
        {#each data.first as album (album.id)}
          <div role="listitem">
            <VeiledTile pictures={[album.cover]} title={albumTitle(album)} spoken={text.spokenAlbum(albumTitle(album), albumArtist(album))} {width} href={href('/album/' + album.id)} onmenu={(event) => void openAlbumMenu({ x: event.clientX, y: event.clientY }, album)} />
          </div>
        {/each}
      {/if}
      {#each pins.length ? pins : few as item (item.key)}<div role="listitem"><ItemTile {item} {width} /></div>{/each}
      {#if few.length || (pins.length < MOST_PINS && pins.length % columns)}<div role="listitem"><AddTile icon="plus" text={text.homePinSomething} onclick={choose} /></div>{/if}
    {/snippet}
  </Board>
  {#each data.shelves.filter(({ shown }) => shown) as shelf (shelf.section)}
    <Section title={shelf.title} all={shelf.all && href(shelf.all)}><HomeShelf {shelf} /></Section>
  {/each}
{/if}

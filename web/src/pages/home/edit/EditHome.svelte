<script lang="ts">
// Home while it is edited. Everything keeps its place: the pins get a cross, the sections a switch and a handle.
import { router } from '$/app/router.svelte';
import { player } from '$/backend/player.svelte';
import { homePinned, homePinSomething, homeRecent } from '$/shared/texts';
import AddTile from '$/ui/AddTile.svelte';
import Done from '$/ui/Done.svelte';
import IconButton from '$/ui/IconButton.svelte';
import ItemTile from '$/ui/ItemTile.svelte';
import { overlay } from '$/ui/overlay.svelte';
import { MOST_PINS } from 'sotto';
import Board from '../Board.svelte';
import HomeHead from '../HomeHead.svelte';
import { board, type HomeData } from '../data';
import { choosePins } from './choose';
import EditPins from './EditPins.svelte';
import EditShelves from './EditShelves.svelte';

let { data }: { data: HomeData } = $props();
const { pins, few, recent } = $derived(board(data, player.track?.album));

function key(event: KeyboardEvent) {
  if (event.key !== 'Escape' || event.defaultPrevented || overlay.menu || overlay.dialog) return;
  event.preventDefault();
  router.back();
}
</script>

<svelte:window onkeydown={key} />
<Done onclick={() => router.back()} />
<HomeHead editing />
<Board title={pins.length ? homePinned : homeRecent} {recent}>
  {#snippet corner(columns)}
    <!-- With full rows there is no place for the tile that adds one. -->
    {#if pins.length && pins.length < MOST_PINS && pins.length % columns === 0}<span class="plus"><IconButton icon="plus" look="tool" label={homePinSomething} onclick={choosePins} /></span>{/if}
  {/snippet}
  {#snippet tiles(width, columns, gap)}
    <EditPins {pins} {width} {columns} {gap} />
    {#each few as item (item.key)}<div role="listitem" inert><ItemTile {item} {width} still /></div>{/each}
    {#if !pins.length || (pins.length < MOST_PINS && pins.length % columns)}<div role="listitem"><AddTile icon="plus" text={homePinSomething} onclick={choosePins} /></div>{/if}
  {/snippet}
</Board>
<EditShelves shelves={data.shelves} />

<style>
  .plus { margin: -3px 0 -4px; }
  .plus > :global(button) { --side: var(--row-button); }
</style>

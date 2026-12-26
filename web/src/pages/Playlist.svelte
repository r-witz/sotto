<script lang="ts">
import { Kind, LIKED, type Change, type Id } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { playlistTitle } from '$/app/names';
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { player } from '$/backend/player.svelte';
import { openPlaylistMenu } from '$/menus/album';
import { editing } from '$/menus/playlist.svelte';
import { length } from '$/shared/format';
import * as text from '$/shared/texts';
import { albumCover } from '$/shared/tokens';
import Empty from '$/ui/Empty.svelte';
import Finder from '$/ui/Finder.svelte';
import Hero from '$/ui/Hero.svelte';
import { noteChange, overlay, sayChange } from '$/ui/overlay.svelte';
import PlaylistCover from '$/ui/PlaylistCover.svelte';
import TrackRows from '$/ui/TrackRows.svelte';
import { tools, type PlaylistData } from './playlist';

let { data }: { data: PlaylistData } = $props();
const playlist = $derived(data.playlist);
const id = $derived(playlist.id);
const title = $derived(playlistTitle(playlist));
const liked = $derived(id === LIKED);
const changes = $derived(liked || playlist.canEdit);
const edited = $derived(changes && editing.id === id);

function look(name: string) { tools.find = name; void router.reload(); }
// All tracks are there while it is edited. It ends when another page comes.
$effect(() => { if (edited && tools.find) look(''); });
$effect(() => { const mine = id; return () => { if (editing.id === mine) editing.id = 0; }; });

function play(start: number) {
  if (tools.find) void library.api.playTracks(data.tracks.list.ids, { start, from: Kind.PLAYLIST, fromId: id });
  else player.play(Kind.PLAYLIST, id, start);
}

/** What was changed in a list, until the backend gives a new one. */
let changed = $state.raw<{ tracks: PlaylistData['tracks']; order: readonly number[] }>();
const order = $derived(changed?.tracks === data.tracks ? changed.order : undefined);
/** One change after the other, because each says a place in the list that the one before has left. */
let work: Promise<unknown> = Promise.resolve();
function change(to: readonly number[], run: () => Promise<Change>): Promise<Change> {
  const mine = (changed = { tracks: data.tracks, order: to }), done = work.then(run);
  work = done.then(() => router.reload()).catch(() => {}).then(() => { if (changed === mine) changed = undefined; });
  return done;
}
const orderNow = () => order ?? Array.from({ length: data.tracks.count }, (_, index) => index);
/** Where a track is in the whole playlist, if so many of the same are before it. */
async function placeOf(track: Id, before: number): Promise<number> {
  const { ids } = await library.api.list(Kind.TRACK, { of: Kind.PLAYLIST, id, first: 0 });
  return ids.findIndex((one) => one === track && !before--);
}
function remove(index: number) {
  const now = orderNow(), ids = now.map((at) => data.tracks.id(at)), track = ids[index]!, name = data.tracks.at(now[index]!)?.title ?? '', found = tools.find !== '';
  const before = ids.slice(0, index).filter((one) => one === track).length;
  void sayChange(text.messageRemovedFromPlaylist(name), change(now.toSpliced(index, 1), async () => library.api.playlistRemove(id, found ? await placeOf(track, before) : index, 1)));
}
function move(from: number, to: number) {
  const now = orderNow();
  noteChange(change(now.toSpliced(from, 1).toSpliced(to, 0, now[from]!), () => library.api.playlistMove(id, from, to)));
}

function rename(event: Event & { currentTarget: HTMLInputElement }) {
  const name = event.currentTarget.value.trim();
  if (name && name !== title) void sayChange(text.messagePlaylistRenamed(name), library.api.renamePlaylist(id, name)); else event.currentTarget.value = title;
}
function key(event: KeyboardEvent) {
  if (event.key === 'Escape' && edited && !overlay.menu && !overlay.dialog) done();
}
function done() {
  (document.activeElement as HTMLElement | null)?.blur(); // leaving the field saves the name
  editing.id = 0;
}
/** A new playlist waits for its name. */
function begin(field: HTMLInputElement) {
  if (!editing.fresh) return;
  editing.fresh = false;
  field.focus();
  field.select();
}
</script>

<svelte:window onkeydown={key} />

{#snippet name()}
  <input class="name" value={title} aria-label={text.playlistName} autocomplete="off" spellcheck="false" {@attach begin} onchange={rename} onkeydown={(event) => { if (event.key === 'Enter') event.currentTarget.blur(); }} />
{/snippet}

<div class="stack">
  <Hero
    {title} kind={Kind.PLAYLIST} {id} tracks={playlist.tracks} lines={[[text.countTracks(playlist.tracks), playlist.length ? length(playlist.length) : ''].filter(Boolean).join(', ')]}
    name={edited && !liked ? name : undefined} onmenu={(place) => openPlaylistMenu(place, playlist)} ondone={edited ? done : undefined}
  >
    {#snippet art()}<PlaylistCover {playlist} size={layout.size(albumCover)} stack />{/snippet}
    {#snippet end()}{#key edited}<Finder look="glass" label={text.libraryFindInThisPlaylist} value={tools.find} oninput={look} />{/key}{/snippet}
  </Hero>
</div>
{#if data.tracks.count}
  <TrackRows tracks={data.tracks} {order} label={title} onplay={play} onremove={changes ? remove : undefined} editing={edited} onmove={liked ? undefined : move} />
{:else if tools.find}<Empty title={text.libraryNoTrackMatches} detail={text.libraryTryFewerWords} />
{:else}<Empty title={liked ? text.playlistLikedEmpty : text.playlistEmpty} detail={liked ? text.playlistLikedEmptyDetail : text.playlistEmptyDetail} />{/if}

<style>
  /* The Done button stays in reach in the whole page, not only beside the cover. */
  .stack { display: contents; --stack-near-rise: var(--stack-near-rise-large); --stack-far-rise: var(--stack-far-rise-large); --stack-radius: var(--stack-radius-large); }
  .name {
    display: block; width: calc(100% + 2 * var(--name-field-padding)); height: 1.16em; margin: 0 calc(0px - var(--name-field-padding)); padding: 0 var(--name-field-padding); border: 0;
    border-radius: var(--name-field-radius); background: var(--card); box-shadow: var(--shadow-card); caret-color: var(--at); letter-spacing: inherit; word-spacing: inherit;
    user-select: text; -webkit-user-select: text;
  }
  .name:focus { outline: none; box-shadow: var(--shadow-field-focus); }
  @media (max-width: 760px) {
    .stack :global(.art) { margin-top: 20px; }
    .name { height: 1.4em; text-align: center; }
  }
</style>

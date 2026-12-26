<script lang="ts">
import { Kind, type Id } from 'sotto';
import { layout } from '$/app/layout.svelte';
import { artistDetail, artistOf } from '$/app/names';
import { href, router } from '$/app/router.svelte';
import { scroller } from '$/app/scroller.svelte';
import { ALL, LYRICS, search } from '$/app/search.svelte';
import { library } from '$/backend/library.svelte';
import { time } from '$/shared/format';
import * as text from '$/shared/texts';
import { decadeGap, decadesColumns, genresColumns, rowArtistCover, rowRecentCover, tileWideGap, wideTileRatio } from '$/shared/tokens';
import AlbumTile from '$/ui/AlbumTile.svelte';
import Cover from '$/ui/Cover.svelte';
import Empty from '$/ui/Empty.svelte';
import IconButton from '$/ui/IconButton.svelte';
import ItemRow from '$/ui/ItemRow.svelte';
import Marked from '$/ui/Marked.svelte';
import { noteChange, sayChange } from '$/ui/overlay.svelte';
import PlaylistTile from '$/ui/PlaylistTile.svelte';
import Section from '$/ui/Section.svelte';
import Segmented from '$/ui/Segmented.svelte';
import TileRow from '$/ui/TileRow.svelte';
import TrackRows from '$/ui/TrackRows.svelte';
import VeiledTile from '$/ui/VeiledTile.svelte';
import VirtualGrid from '$/ui/VirtualGrid.svelte';
import Best from './Best.svelte';
import Head from './Head.svelte';
import type { SearchData } from './page';

let { data }: { data: SearchData } = $props();
const { found, scope } = $derived(data);
const words = $derived(data.text.trim());
const all = $derived(scope === ALL);
const on = (kind: Kind) => all || scope === kind;

/** Searches again for what was typed meanwhile, one search after the other. One that fails is not tried again until something else was typed. */
let busy = $state.raw(false), tried = '';
$effect(() => {
  const wanted = search.scope + search.text;
  if (busy || wanted === tried || wanted === data.scope + data.text) return;
  busy = true;
  tried = wanted;
  router.reload().then(() => scroller.to(0), console.error).finally(() => { busy = false; });
});

const kinds = $derived(found ? [
  { value: Kind.TRACK, text: text.searchTracks, count: found.tracks.count }, { value: Kind.ALBUM, text: text.searchAlbums, count: found.albums.length + Number(found.best?.kind === Kind.ALBUM) },
  { value: Kind.ARTIST, text: text.searchArtists, count: found.artists.length }, { value: Kind.PLAYLIST, text: text.searchPlaylists, count: found.playlists.length },
  { value: LYRICS, text: text.searchLyrics, count: found.lyrics.length },
].filter(({ count }) => count) : []);
const count = $derived(kinds.reduce((sum, kind) => sum + kind.count, 0));

const remember = (kind: Kind, id: Id) => void library.api.rememberSearch(kind, id);
/** What was opened from the results is a recent search from now on. */
function opened(event: MouseEvent) {
  const [, kind, id] = /\/(album|artist|playlist)\/(\d+)$/.exec((event.target as Element).closest('a')?.pathname ?? '') ?? [];
  if (found && kind) remember({ album: Kind.ALBUM, artist: Kind.ARTIST, playlist: Kind.PLAYLIST }[kind]!, Number(id));
}
function play(start: number) {
  remember(Kind.TRACK, found!.tracks.id(start));
  void library.api.playTracks(found!.tracks.list.ids, { start });
}
async function sing(start: number) {
  const { track, time: from } = found!.lyrics[start]!;
  remember(Kind.TRACK, track.id);
  await library.api.playTracks(found!.lyrics.map((hit) => hit.track.id), { start });
  if (from) await library.api.seek(from);
}
async function forget(kind: Kind, id: Id) {
  const change = library.api.forgetSearch(kind, id);
  if (id) noteChange(change); else void sayChange(text.messageRecentCleared, change);
  await change;
  await router.reload();
}
</script>

{#snippet tracks()}<TrackRows tracks={found!.tracks} label={text.searchTracks} most={all ? 6 : undefined} query={words} onplay={play} />{/snippet}

<Head />
<!-- svelte-ignore a11y_click_events_have_key_events (it only takes notice of the links inside) -->
<div class="results" onclick={opened} role="presentation">
  {#if !found}
    {#if data.recent.length}
      <Section title={text.searchRecent} tight>
        {#snippet end()}<button type="button" class="clear" onclick={() => void forget(Kind.NOTHING, 0)}>{text.searchClearRecent}</button>{/snippet}
        <ul class="recent">
          {#each data.recent as item (item.key)}
            <li><ItemRow {item} /><IconButton icon="close" look="row" label={text.searchRemoveRecent(item.title)} onclick={() => void forget(item.kind, item.id)} /></li>
          {/each}
        </ul>
      </Section>
    {/if}
    {#if data.genres.length}
      <Section title={text.searchYourGenres} tight>
        <TileRow items={data.genres} columns={genresColumns} gap={tileWideGap} rows={Infinity} phoneRows={Infinity}>
          {#snippet item(genre, width)}<VeiledTile pictures={[genre.cover]} title={genre.name} detail={text.countAlbums(genre.albums)} {width} height={width / layout.size(wideTileRatio)} href={href('/genre/' + genre.id)} />{/snippet}
        </TileRow>
      </Section>
    {/if}
    {#if data.decades.length}
      <div class="decades">
        <Section title={text.searchDecades} tight>
          <TileRow items={data.decades} columns={decadesColumns} gap={decadeGap} rows={Infinity} phoneRows={Infinity}>
            {#snippet item(decade, width)}<VeiledTile pictures={[decade.cover]} title={decade.name || text.searchBeforeNineteenSeventy} detail={text.countAlbums(decade.albums)} {width} href={href('/decade/' + decade.id)} />{/snippet}
          </TileRow>
        </Section>
      </div>
    {/if}
  {:else}
    <p class="said" role="status">{count ? text.countResults(count) : ''}</p>
    {#if kinds.length > 1}
      <div class="kinds"><Segmented look="chips" label={text.searchShow} choices={[{ value: ALL, text: text.searchAll }, ...kinds]} value={scope} onchange={(kind) => { search.scope = kind; }} /></div>
    {/if}
    {#if found.best}
      <div class="top">
        <section><h2>{text.searchBestMatch}</h2><Best item={found.best} /></section>
        {#if found.tracks.count}<section class="beside"><h2>{text.searchTracks}</h2>{@render tracks()}</section>{/if}
      </div>
    {:else if on(Kind.TRACK) && found.tracks.count}<Section title={text.searchTracks} tight />{@render tracks()}{/if}
    {#if on(Kind.ALBUM) && found.albums.length}
      <Section title={text.searchAlbums} />
      <VirtualGrid count={found.albums.length} most={all ? layout.size([2, 1, 1]) : undefined} label={text.searchAlbums} words={layout.phone ? 45 : 48}>
        {#snippet item(index, width, reach)}<AlbumTile album={found.albums[index]!} {width} {reach} />{/snippet}
      </VirtualGrid>
    {/if}
    {#if on(Kind.ARTIST) && found.artists.length && !(found.best?.kind === Kind.ARTIST && found.artists.length === 1)}
      <Section title={text.searchArtists} tight />
      <ul class={['artists', { some: all }]}>
        {#each found.artists as artist (artist.id)}
          <li>
            <a class="line" href={href('/artist/' + artist.id)}>
              <span class="art round"><Cover cover={artist.cover} size={rowArtistCover} round /></span>
              <span class="words"><b class="cut"><Marked text={artist.name || text.unknownArtist} query={words} /></b><small>{artistDetail(artist)}</small></span>
            </a>
          </li>
        {/each}
      </ul>
    {/if}
    {#if on(Kind.PLAYLIST) && found.playlists.length}
      <Section title={text.searchPlaylists}>
        <TileRow items={found.playlists} phoneRows={all ? 3 : Infinity} rows={all ? 1 : Infinity}>
          {#snippet item({ playlist, matches }, width)}<PlaylistTile {playlist} {width} detail={matches ? text.countMatchingTracks(matches) : undefined} />{/snippet}
        </TileRow>
      </Section>
    {/if}
    {#if on(LYRICS) && found.lyrics.length}
      <Section title={text.searchInLyrics} tight />
      <ul class="lyrics">
        {#each found.lyrics as { track, line, time: from }, i (track.id)}
          <li>
            <button type="button" class="line" onclick={() => void sing(i)}>
              <span class="art"><Cover cover={track.cover} size={rowRecentCover} /></span>
              <span class="words"><span class="cut"><Marked text={line} query={words} /></span><small class="cut">{track.title}, {artistOf(track)}</small></span>
              {#if from !== null}<span class="num">{time(from)}</span>{/if}
            </button>
          </li>
        {/each}
      </ul>
    {/if}
    {#if !count}<Empty title={text.searchNoResults(words)} detail={text.searchNoResultsDetail} />{/if}
  {/if}
</div>

<style>
  ul { list-style: none; margin: 0; padding: 0; }
  .said { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  .clear { font: var(--type-text-button); color: var(--text2); padding: 8px 0; }
  .recent { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 4px 36px; }
  .recent li { position: relative; }
  .recent :global(.item) { padding-right: 48px; }
  .recent :global(.icon-button) { position: absolute; right: -2px; top: 13px; }
  .kinds { padding: 0 var(--page-margin); }
  .kinds :global(.segments) { flex-wrap: wrap; }
  .top { display: grid; grid-template-columns: var(--best-cover) minmax(0, 1fr); gap: 36px; padding: 26px var(--page-margin) 0; }
  h2 { font: var(--type-section-title); letter-spacing: var(--tracking-section-title); margin-bottom: 12px; }
  .beside :global(.tracks) { margin: 0 -12px; padding: 0; }
  .artists { display: grid; grid-template-columns: repeat(auto-fill, minmax(260px, 1fr)); gap: 2px 12px; padding: 0 calc(var(--page-margin) - 12px); }
  .lyrics { padding: 0 calc(var(--page-margin) - 12px); }
  .line { display: flex; align-items: center; gap: 14px; width: 100%; height: var(--row-recent); padding: 0 12px; border-radius: var(--row-recent-radius); }
  .line:focus-visible { outline-offset: -2px; border-radius: var(--row-recent-radius); }
  .line:active { background: var(--fill); }
  .art { flex: none; width: var(--row-recent-cover); height: var(--row-recent-cover); border-radius: var(--row-recent-cover-radius); overflow: hidden; }
  .artists .line { height: var(--row-artist); border-radius: 16px; }
  .round { width: var(--row-artist-cover); height: var(--row-artist-cover); border-radius: 50%; }
  .words { flex: 1; min-width: 0; }
  .words > * { display: block; }
  .words b { font: var(--type-recent-title); font-weight: 600; }
  .lyrics .words { font: var(--type-lyric-match); }
  .words small { font: var(--type-recent-detail); color: var(--text2); }
  .line .num { font: var(--type-track-time); color: var(--text2); }
  @media (hover: hover) { .clear:hover { color: var(--text); } .line:hover { background: var(--fill); } }
  @media (min-width: 761px) {
    .beside :global(:is(.album, .quality)) { display: none; }
    .beside :global(.full) { grid-template-columns: var(--row-number) minmax(0, 1.5fr) minmax(0, 1fr) auto 48px; }
  }
  @media (max-width: 760px) {
    .recent { grid-template-columns: minmax(0, 1fr); gap: 0; }
    .recent li:nth-child(n + 5) { display: none; }
    .recent :global(.icon-button) { --side: 44px; right: -10px; top: 7px; }
    .kinds { padding-top: 14px; }
    .top { grid-template-columns: minmax(0, 1fr); gap: 22px; padding-top: 18px; }
    .artists { grid-template-columns: minmax(0, 1fr); }
    .decades { --type-wide-tile-title: var(--type-decade-title); --type-tile-detail: var(--type-decade-detail); }
    .decades :global(.words) { left: 10px; right: 8px; bottom: 9px; }
  }
</style>

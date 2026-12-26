<script lang="ts">
// A list of tracks of any length.
import type { Track } from 'sotto';
import { layout } from '$/app/layout.svelte';
import type { Rows } from '$/backend/rows.svelte';
import { menuRemoveFromPlaylist } from '$/shared/texts';
import { rowTrack } from '$/shared/tokens';
import TrackRow from './TrackRow.svelte';
import VirtualList from './VirtualList.svelte';

interface Props {
  tracks: Rows<Track>;
  label: string;
  /** Only the first so many. */
  most?: number;
  query?: string;
  onplay(index: number): void;
  /** For a playlist that can be changed. */
  onremove?(index: number): Promise<void>;
  /** The rows have a cross, and a handle if there is `onmove`. */
  editing?: boolean;
  onmove?(from: number, to: number): Promise<void>;
}
let { tracks, label, most = Infinity, query, onplay, onremove, editing, onmove }: Props = $props();
let selected = $state.raw(-1);
let list = $state.raw<VirtualList>();

async function remove(index: number) {
  await onremove!(index);
  list?.close(index); // it is gone with its last track
}

function key(event: KeyboardEvent) {
  const row = (event.target as Element).closest<HTMLElement>('[data-row]')?.dataset.row;
  if (event.key !== 'Delete' || !row || !onremove) return;
  event.preventDefault();
  void remove(Number(row));
}
</script>

<div class="tracks" onkeydown={key} role="presentation">
  <VirtualList bind:this={list} count={Math.min(tracks.count, most)} height={layout.size(rowTrack)} {label} onnear={(from, to) => tracks.ahead(from, to)} onmove={editing ? onmove : undefined}>
    {#snippet row(index, reach)}
      <TrackRow
        {reach} {query} track={tracks.at(index)} number={index + 1} selected={selected === index} onselect={() => { selected = index; }} onplay={() => onplay(index)}
        extra={onremove && [{ icon: 'trash', text: menuRemoveFromPlaylist, run: () => void remove(index) }]} onremove={editing ? () => void remove(index) : undefined} movable={editing && onmove !== undefined}
      />
    {/snippet}
  </VirtualList>
</div>

<style>
  .tracks { padding: 0 var(--rows-margin); }
</style>

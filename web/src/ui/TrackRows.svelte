<script lang="ts">
// A list of tracks of any length.
import type { Track } from 'sotto';
import { layout } from '$/app/layout.svelte';
import type { Rows } from '$/backend/rows.svelte';
import { menuKeyDelete, menuRemoveFromPlaylist } from '$/shared/texts';
import { rowTrack } from '$/shared/tokens';
import MovableList from './MovableList.svelte';
import TrackRow from './TrackRow.svelte';

interface Props {
  tracks: Rows<Track>;
  /** Which of them, if not all in their order: what was changed shows before the backend has made it. */
  order?: readonly number[];
  label: string;
  /** Only the first so many. */
  most?: number;
  query?: string;
  onplay(index: number): void;
  /** For a playlist that can be changed. Both must change the order at once. */
  onremove?(index: number): void;
  onmove?(from: number, to: number): void;
  /** The rows have a cross, and a handle if there is `onmove`. */
  editing?: boolean;
}
let { tracks, order, label, most = Infinity, query, onplay, onremove, onmove, editing }: Props = $props();
let selected = $state.raw(-1);
</script>

<div class="tracks">
  <MovableList count={Math.min(order?.length ?? tracks.count, most)} height={layout.size(rowTrack)} {label} onnear={(from, to) => tracks.ahead(from, to)} onmove={editing ? onmove : undefined} {onremove} anywhere>
    {#snippet row(index, reach, remove)}
      <TrackRow
        {reach} {query} track={tracks.at(order?.[index] ?? index)} number={index + 1} selected={selected === index} onselect={() => { selected = index; }} onplay={() => onplay(index)}
        extra={onremove && [{ icon: 'close', text: menuRemoveFromPlaylist, key: menuKeyDelete, run: remove }]} onremove={editing ? remove : undefined} movable={editing && onmove !== undefined}
      />
    {/snippet}
  </MovableList>
</div>

<style>
  .tracks { padding: 0 var(--rows-margin); }
</style>

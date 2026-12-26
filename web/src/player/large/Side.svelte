<script lang="ts">
// What comes next, or the lyrics, in a part of the window that scrolls.
import { Scroller } from '$/app/scroller.svelte';
import type { Side } from '../view.svelte';
import Lyrics from './Lyrics.svelte';
import UpNext from './UpNext.svelte';

/** `large`: in the large player, where it fades out at the top and at the bottom. */
let { side, large }: { side: Side; large?: boolean } = $props();
// svelte-ignore state_referenced_locally
const scroller = new Scroller(() => (large ? [26, 44] : [0, 0]));
</script>

<div class={['side', { large }]} tabindex="-1" {@attach scroller.attach}>
  <div {@attach scroller.attachContent}>{#if side === 'queue'}<UpNext {scroller} {large} />{:else}<Lyrics {scroller} {large} />{/if}</div>
</div>

<style>
  .side { height: 100%; min-height: 0; overflow: hidden auto; overscroll-behavior: contain; scrollbar-width: none; }
  .side:focus-visible { outline: none; }
  .large { -webkit-mask: linear-gradient(transparent, #000 26px, #000 calc(100% - 44px), transparent); mask: linear-gradient(transparent, #000 26px, #000 calc(100% - 44px), transparent); }
</style>

<script lang="ts" module>
// The buttons that the player bar and the large player have in common.
import { Repeat } from 'sotto';
import { isLiked, toggleLike } from '$/backend/likes.svelte';
import { player } from '$/backend/player.svelte';
import type { IconName } from '$/shared/icons';
import * as text from '$/shared/texts';

interface Button { icon: IconName; label: string; run(): void; on?: boolean; pressed?: boolean; disabled?: boolean }
const repeats: Record<Repeat, [IconName, string]> = {
  [Repeat.OFF]: ['repeat', text.playerRepeatOff], [Repeat.ALL]: ['repeat', text.playerRepeatAll], [Repeat.ONE]: ['repeat-one', text.playerRepeatOne],
};
const buttons = {
  shuffle: () => ({ icon: 'shuffle', label: text.playerShuffle, on: player.state.shuffle, pressed: player.state.shuffle, run: () => player.toggleShuffle() }),
  previous: () => ({ icon: 'previous', label: text.playerPrevious, disabled: !player.state.canPrevious && !player.track, run: () => player.previous() }),
  next: () => ({ icon: 'next', label: text.playerNext, disabled: !player.state.canNext, run: () => player.next() }),
  // Its name says which of the three it is.
  repeat: () => { const [icon, label] = repeats[player.state.repeat]; return { icon, label, on: player.state.repeat !== Repeat.OFF, run: () => player.nextRepeat() }; },
  like: () => {
    const track = player.track!, liked = isLiked(track);
    return { icon: liked ? 'heart-fill' : 'heart', label: liked ? text.playerLiked : text.playerLike, on: liked, pressed: liked, run: () => void toggleLike(track) };
  },
} satisfies Record<string, () => Button>;
</script>

<script lang="ts">
import IconButton from '$/ui/IconButton.svelte';
let { what }: { what: keyof typeof buttons } = $props();
const button: Button = $derived(buttons[what]());
</script>

<IconButton icon={button.icon} label={button.label} on={button.on} pressed={button.pressed} disabled={button.disabled} onclick={button.run} />

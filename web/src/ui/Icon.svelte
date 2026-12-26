<script lang="ts">
// An icon from the sheet in index.html. It has no name for screen readers: that is up to what it stands on.
import type { IconName } from '$/shared/icons';
let { name, size = 20 }: { name: IconName; size?: number } = $props();
</script>

<svg aria-hidden="true" width={size} height={size}><use href="#i-{name}" /></svg>

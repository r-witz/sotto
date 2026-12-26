<script lang="ts">
// On a phone: the server cannot be reached. Settings says more.
import { router } from '$/app/router.svelte';
import { library } from '$/backend/library.svelte';
import { problemNoConnection } from '$/shared/texts';
import IconButton from '$/ui/IconButton.svelte';
</script>

{#if library.offline}<IconButton icon="cloud-off" look="tool" label={problemNoConnection} onclick={() => router.go('/settings')} />{/if}

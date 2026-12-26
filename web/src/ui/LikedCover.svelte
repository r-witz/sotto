<script lang="ts">
// The cover of the liked tracks: a heart on the accent colour.
import Icon from './Icon.svelte';
</script>

<span class="liked" data-cover><Icon name="heart-fill" /></span>

<style>
  .liked { display: grid; place-items: center; width: 100%; height: 100%; border-radius: inherit; background: var(--a); color: var(--ona); }
  .liked > :global(svg) { width: 42%; height: 42%; }
</style>

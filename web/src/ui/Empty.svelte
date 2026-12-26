<script lang="ts">
// What stands where a list would be.
let { title, detail }: { title: string; detail?: string } = $props();
</script>

<div class="empty"><h2>{title}</h2>{#if detail}<p>{detail}</p>{/if}</div>

<style>
  .empty { padding: 40px var(--page-margin); text-align: center; }
  h2 { font: var(--type-empty-title); }
  p { color: var(--text2); margin-top: 4px; }
</style>

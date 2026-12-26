<script lang="ts">
// Settings, Look: light, dark, or what the device says.
import { theme, type Choice } from '$/app/theme.svelte';
import * as text from '$/shared/texts';
import { arrows } from '$/ui/arrows';

const themes: { value: Choice; name: string }[] = [
  { value: 'light', name: text.settingsThemeLight }, { value: 'dark', name: text.settingsThemeDark }, { value: 'system', name: text.settingsThemeSystem },
];
function key(event: KeyboardEvent) {
  const next = arrows(event);
  if (next >= 0) theme.choice = themes[next]!.value;
}
</script>

<section>
  <h2>{text.settingsTheme}</h2>
  <div class="themes" role="radiogroup" tabindex="-1" aria-label={text.settingsTheme} onkeydown={key}>
    {#each themes as { value, name } (value)}
      <button type="button" role="radio" aria-checked={theme.choice === value} tabindex={theme.choice === value ? 0 : -1} onclick={() => { theme.choice = value; }}>
        <!-- A small picture of the window: places, covers and the player. The device's own choice shows both, cut across. -->
        <span class={['window', value]} aria-hidden="true">{#each value === 'system' ? ['light', 'dark'] : [value] as look}<span class={['page', look]}><i></i><i></i><i></i><b></b></span>{/each}</span>
        <span class="name">{name}</span>
      </button>
    {/each}
  </div>
</section>

<style>
  h2 { font: var(--type-setting-title); letter-spacing: var(--tracking-setting-title); margin-bottom: 12px; }
  .themes { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 16px; }
  button { text-align: center; }
  button:focus-visible { border-radius: var(--theme-radius); }
  .window { display: block; position: relative; aspect-ratio: var(--theme-ratio); border-radius: var(--theme-radius); overflow: hidden; box-shadow: 0 0 0 1px var(--line); }
  [aria-checked="true"] .window { box-shadow: 0 0 0 3px var(--page), 0 0 0 6px var(--a); }
  .name { display: block; margin-top: 11px; font: var(--type-theme-name); color: var(--text2); }
  [aria-checked="true"] .name { color: var(--text); }
  /* These show the other theme too, so they cannot use its colours by name. */
  .page {
    --part: rgb(12 12 14 / .13); --bar: #fff; position: absolute; inset: 0; padding: 13% 8% 0 32%; display: grid; grid-template-columns: repeat(3, 1fr); gap: 7%; align-content: start;
    background: linear-gradient(160deg, color-mix(in srgb, var(--a) 26%, #fff), #fbfbfc 70%);
  }
  .dark { --part: rgb(255 255 255 / .17); --bar: #29292e; background: linear-gradient(160deg, color-mix(in srgb, var(--a) 34%, #0b0b0d), #0b0b0d 70%); }
  .system .dark { clip-path: polygon(100% 0, 100% 100%, 0 100%); }
  .page::before {
    content: ""; position: absolute; left: 8%; top: 15%; width: 15%; height: 34%;
    background: linear-gradient(var(--part) 0 0) 0 0 / 100% 16% no-repeat, linear-gradient(var(--part) 0 0) 0 50% / 80% 16% no-repeat, linear-gradient(var(--part) 0 0) 0 100% / 90% 16% no-repeat;
  }
  i { aspect-ratio: 1; border-radius: 24%; background: var(--part); }
  b { position: absolute; left: 32%; right: 8%; bottom: 11%; height: 19%; border-radius: 9px; background: var(--bar); box-shadow: 0 2px 8px rgb(0 0 0 / .14); }
  b::before { content: ""; position: absolute; left: 6%; top: -1px; width: 42%; height: 3px; border-radius: 2px; background: var(--a); }
  @media (max-width: 760px) { .themes { gap: 10px; } }
</style>

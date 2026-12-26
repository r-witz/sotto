// Makes Svelte's runtime smaller, by leaving out what this app never uses.
//
// The runtime keeps switches for pages made on a server, the syntax of Svelte 4, async components, tracing and other renderers. They are variables, so the bundler
// has to keep what is behind them. As constants, all of that code disappears.
//
// It also turns objects in $state into proxies. Here all state is $state.raw, which is replaced and never changed inside. So the proxies go too, and $state is an error.
import type { Plugin } from 'vite';

const constants: Record<string, string[]> = {
  'flags/index.js': ['async_mode_flag', 'legacy_mode_flag', 'tracing_mode_flag', 'custom_renderers_flag'],
  'client/dom/hydration.js': ['hydrating', 'hydrating_data'],
};

export function smallSvelte(): Plugin[] {
  return [{
    name: 'small-svelte',
    apply: 'build',
    transform: {
      filter: { id: /svelte\/src\/(utils|internal\/(flags\/index|client\/dom\/hydration|client\/reactivity\/(sources|props)))\.js$/ },
      handler(code, id) {
        const change = (was: string, now: string) => {
          if (!code.includes(was)) this.error(`Svelte has changed: there is no "${was}" in ${id}. Look at build/svelte.ts again.`);
          code = code.replaceAll(was, now);
        };
        for (const name of Object.entries(constants).find(([file]) => id.endsWith(file))?.[1] ?? []) {
          change(`export let ${name} = false;`, `export const ${name} = false;`);
          code = code.replaceAll(new RegExp(`^\\t${name} = .*;$`, 'gm'), '');
        }
        if (/(sources|props)\.js$/.test(id)) change('? proxy(value) : value', '? value : value');
        // Nothing uses this list of attributes, but the bundler does not dare to drop one list that is spread into another.
        if (/src\/utils\.js$/.test(id)) {
          change('const DOM_PROPERTIES = [', 'const DOM_PROPERTIES = /* @__PURE__ */ (() => [');
          code = code.replace(/(const DOM_PROPERTIES = [^\]]*\]);/, '$1)();');
        }
        return { code, map: null };
      },
    },
  }, {
    // Vite wraps every import on demand in code that first fetches style sheets. There is only one here, which is always loaded.
    name: 'plain-import',
    apply: 'build',
    enforce: 'pre',
    load: { filter: { id: /vite\/preload-helper\.js$/ }, handler: () => 'export const __vitePreload = (load) => load();' },
  }, {
    name: 'raw-state',
    enforce: 'pre',
    transform: {
      filter: { id: /\/src\/.*\.svelte(\.ts)?$/, code: /\$state\s*[(<]/ },
      handler(_, id) { if (!id.includes('node_modules')) this.error(`${id}: use $state.raw instead of $state. build/svelte.ts says why.`); },
    },
  }];
}

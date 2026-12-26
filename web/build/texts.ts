// Writes the texts that never change into the components, before Svelte compiles them.
//
// Svelte cannot know that something imported stays the same, so for {text.dialogCancel} it makes a function that would update it. With {'Cancel'} in its
// place, the word becomes a part of the HTML and costs nothing more. For all texts together that is several KB.
import { readFileSync } from 'node:fs';
import path from 'node:path';
import type { Plugin } from 'vite';

const file = path.resolve(import.meta.dirname, '../src/shared/texts.ts');

export function texts(): Plugin {
  const fixed = new Map<string, string>();
  return {
    name: 'texts',
    apply: 'build',
    enforce: 'pre',
    buildStart() {
      for (const [, name, value] of readFileSync(file, 'utf8').matchAll(/^export const (\w+) = ('(?:[^'\\]|\\.)*');$/gm)) fixed.set(name!, value!);
      if (fixed.size < 100) this.error('The texts look different now. Look at build/texts.ts again.');
    },
    transform: {
      filter: { id: /\/src\/.*\.(svelte|ts)$/, code: /'(\$|\.)\/(shared\/)?texts'/ },
      handler(code) {
        const all = /^import \* as (\w+) from '\$\/shared\/texts';$/m.exec(code)?.[1];
        if (all) code = code.replaceAll(new RegExp(`(?<![\\w.])${all}\\.(\\w+)`, 'g'), (whole, name: string) => fixed.get(name) ?? whole);
        const found: string[] = [];
        code = code.replace(/^import \{([^}]*)\} from '\$\/shared\/texts';$/m, (_, names: string) => {
          const rest: string[] = [];
          for (const name of names.split(',').map((one) => one.trim()).filter(Boolean)) (fixed.has(name) ? found : rest).push(name);
          return rest.length ? `import { ${rest.join(', ')} } from '$/shared/texts';` : '';
        });
        for (const name of found) code = code.replaceAll(new RegExp(`(?<![\\w.])${name}\\b`, 'g'), () => fixed.get(name)!);
        // {'Cancel'} as an attribute, and between tags. A line break would be lost there.
        code = code.replace(/=\{'([^'"\\{}]*)'\}/g, '="$1"').replace(/\{'([^'\\{}<&]*)'\}/g, '$1');
        return { code, map: null };
      },
    },
  };
}

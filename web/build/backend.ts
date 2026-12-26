// Makes the backend a part of the app. Its web binding (backend/bindings/web) is plain JavaScript that finds its two
// programs next to itself; this says where they are, and gives the app the import 'sotto'.
import { existsSync, realpathSync } from 'node:fs';
import path from 'node:path';
import type { Plugin } from 'vite';

// The real path, because a working copy may reach the backend through a link.
const backend = realpathSync(path.resolve(import.meta.dirname, '../../backend'));
const binding = path.join(backend, 'bindings/web');
/** The folder with sotto.wasm and aeffmpeg.wasm. `zig build wasm` in the backend makes it. */
const built = path.resolve(process.env.SOTTO_WASM ?? path.join(backend, 'zig-out/wasm32'));

export const backendFolders = [binding, path.join(backend, 'include'), built];

export function sottoBackend(): Plugin {
  return {
    name: 'sotto-backend',
    enforce: 'pre',
    config: () => ({ resolve: { alias: [{ find: /^sotto$/, replacement: path.join(binding, 'sotto.js') }] } }),
    buildStart() {
      if (!existsSync(path.join(built, 'sotto.wasm'))) this.error(`There is no ${built}/sotto.wasm. Run "zig build wasm" in ${backend}, or set SOTTO_WASM.`);
    },
    transform: {
      filter: { id: /bindings\/web\/sotto\.js$/ },
      handler: (code) => ({ code: code.replaceAll('../../zig-out/wasm32/', path.relative(binding, built) + '/'), map: null }),
    },
  };
}

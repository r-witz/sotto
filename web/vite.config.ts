import path from 'node:path';
import { svelte } from '@sveltejs/vite-plugin-svelte';
import { defineConfig } from 'vite';
import { backendFolders, sottoBackend } from './build/backend.ts';
import { icons } from './build/icons.ts';
import { smallSvelte } from './build/svelte.ts';
import { texts } from './build/texts.ts';
import { serviceWorker } from './build/worker.ts';

// With these two headers the audio thread makes the sound itself. The real server must send them too: see README.md.
const headers = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp' };

export default defineConfig({
  plugins: [sottoBackend(), icons(), texts(), smallSvelte(), svelte(), serviceWorker()],
  resolve: { alias: { $: path.resolve(import.meta.dirname, 'src') } },
  server: { headers, fs: { allow: ['.', ...backendFolders] } },
  preview: { headers },
  build: {
    target: ['chrome111', 'firefox128', 'safari17'],
    assetsInlineLimit: 0,
    chunkSizeWarningLimit: 200,
    // One style sheet for all parts. Then a part is only its script, and Vite's code that fetches styles before scripts is not needed.
    cssCodeSplit: false,
    modulePreload: false,
    rolldownOptions: {
      output: {
        // The backend's own files are kept apart, so that the size of the app can be measured without them.
        codeSplitting: { groups: [{ name: 'backend', test: /backend\/bindings\/web\// }] },
      },
    },
  },
  worker: { format: 'es' },
});

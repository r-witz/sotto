// Builds the service worker, and tells it which files the app consists of.
import { createHash } from 'node:crypto';
import { readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import type { Plugin } from 'vite';

export function serviceWorker(): Plugin {
  const still = path.resolve(import.meta.dirname, '../public');
  return {
    name: 'service-worker',
    apply: 'build',
    enforce: 'post',
    buildStart() { this.emitFile({ type: 'chunk', id: path.resolve(import.meta.dirname, '../src/worker.ts'), fileName: 'worker.js' }); },
    generateBundle: {
      order: 'post',
      handler(_, bundle) {
        const worker = bundle['worker.js'];
        if (worker?.type !== 'chunk') return this.error('There is no worker.js');
        if (worker.imports.length) this.error('The service worker must not share code with the app');
        const files = [...Object.keys(bundle).filter((name) => name !== 'worker.js' && name !== 'index.html'), ...readdirSync(still)].sort();
        const version = createHash('sha256').update(worker.code);
        for (const name of readdirSync(still)) version.update(readFileSync(path.join(still, name)));
        for (const [name, file] of Object.entries(bundle)) if (name !== 'worker.js') version.update(name + (file.type === 'asset' && name === 'index.html' ? file.source : ''));
        worker.code = worker.code.replace(/\bFILES\b/, JSON.stringify(files)).replace(/\bVERSION\b/, JSON.stringify(version.digest('hex').slice(0, 12)));
      },
    },
  };
}

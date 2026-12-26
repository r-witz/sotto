import path from 'node:path';
import { defineConfig } from '@playwright/test';

/** Everybody who works on a copy of their own gets another port. */
const port = 4200 + [...import.meta.dirname].reduce((sum, letter) => (sum * 31 + letter.charCodeAt(0)) % 700, 0);

export default defineConfig({
  testDir: 'tests',
  globalSetup: './tests/music.ts',
  outputDir: 'node_modules/.cache/results',
  reporter: 'list',
  timeout: 60_000,
  expect: { timeout: 10_000 },
  workers: 3,
  fullyParallel: true,
  // WebKit for Linux sometimes never finishes taking a folder.
  retries: 1,
  use: { baseURL: `http://localhost:${port}` },
  webServer: { command: `node ${path.join(import.meta.dirname, 'tools/serve.ts')} ${port}`, port, reuseExistingServer: false },
  projects: [
    { name: 'build', testMatch: 'build.spec.ts' },
    ...(['chromium', 'firefox', 'webkit'] as const).map((browserName) => ({ name: browserName, testIgnore: 'build.spec.ts', use: { browserName } })),
  ],
});

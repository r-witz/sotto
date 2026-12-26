import path from 'node:path';
import { defineConfig } from '@playwright/test';

/** Everybody who works on a copy of their own gets another port. */
const port = 4200 + [...import.meta.dirname].reduce((sum, letter) => (sum * 31 + letter.charCodeAt(0)) % 700, 0);

const WITHOUT_BROWSER = ['build.spec.ts', 'readable.spec.ts'];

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
    { name: 'build', testMatch: WITHOUT_BROWSER },
    ...(['chromium', 'firefox', 'webkit'] as const).map((browserName) => ({ name: browserName, testIgnore: WITHOUT_BROWSER, use: { browserName } })),
  ],
});

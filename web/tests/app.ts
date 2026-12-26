// What every test needs: a browser with an empty storage, and the app with music in it.
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { expect, test as base, type Page } from '@playwright/test';
import { ALBUMS, music } from './music.ts';

export { ALBUMS, expect };

/** The private storage that the library needs is only there in a browser with a profile. */
export const test = base.extend<{ size: { width: number; height: number }; errors: string[] }>({
  size: [{ width: 1280, height: 800 }, { option: true }],
  errors: [async ({ context }, use) => {
    const errors: string[] = [];
    context.on('weberror', (error) => errors.push(String(error.error())));
    await use(errors);
    expect(errors).toEqual([]);
  }, { auto: true }],
  context: async ({ playwright, browserName, size, baseURL }, use) => {
    const profile = mkdtempSync(path.join(tmpdir(), 'sotto-'));
    const phone = size.width < 500;
    const context = await playwright[browserName].launchPersistentContext(profile, {
      baseURL, viewport: size, hasTouch: phone, colorScheme: 'dark',
      args: browserName === 'chromium' ? ['--mute-audio', '--autoplay-policy=document-user-activation-required'] : [],
      // The browsers must not show up as players in the media panel of whoever runs the tests.
      env: { ...(process.env as Record<string, string>), DBUS_SESSION_BUS_ADDRESS: 'disabled:' },
      firefoxUserPrefs: { 'media.volume_scale': '0.0' },
    });
    // Without this function the app uses an ordinary field for files, which a test can fill in.
    await context.addInitScript(() => { Reflect.deleteProperty(window, 'showDirectoryPicker'); });
    await use(context);
    await context.close();
    rmSync(profile, { recursive: true, force: true });
  },
  page: async ({ context, browserName }, use) => {
    const page = context.pages()[0] ?? (await context.newPage()), goto = page.goto.bind(page), reload = page.reload.bind(page);
    // WebKit ends a page without letting it save. What was changed in its last 300 ms is lost there, and no person is that fast.
    if (browserName === 'webkit') {
      page.goto = async (...all) => { await page.waitForTimeout(500); return goto(...all); };
      page.reload = async (...all) => { await page.waitForTimeout(500); return reload(...all); };
    }
    await use(page);
  },
});

/** Presses a button that asks for a folder, and gives it one. */
export async function choose(page: Page, button: string, folder: string): Promise<void> {
  const chooser = page.waitForEvent('filechooser');
  await page.getByRole('button', { name: button }).click();
  await (await chooser).setFiles(folder);
}

/** Opens the app, chooses the folder and waits for all albums. */
export async function openLibrary(page: Page): Promise<void> {
  await page.goto('/albums');
  await choose(page, 'Choose a folder', music);
  // The app shows Home then.
  await page.getByRole('link', { name: /^(Albums|Library)$/ }).click();
  await expect(page.getByRole('list', { name: 'Albums' }).getByRole('listitem').first()).toHaveAttribute('aria-setsize', String(ALBUMS), { timeout: 45_000 });
}

export const player = (page: Page) => page.getByRole('region', { name: 'Player' });
export const albums = (page: Page) => page.getByRole('list', { name: 'Albums' }).getByRole('listitem');
/** How far the page is scrolled. */
export const top = (page: Page) => page.locator('.scroll').evaluate((scroll) => Math.round(scroll.scrollTop));

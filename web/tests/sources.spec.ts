import { cpSync, readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { music } from './music.ts';
import { choose as chooseFolder, expect, openLibrary, player, saved, test as base } from './app.ts';
import { Navidrome, PASSWORD } from './navidrome.ts';
import type { Page } from '@playwright/test';

const test = base.extend<{ server: Navidrome }>({
  server: async ({}, use) => { const server = await Navidrome.start(); await use(server); server.stop(); },
});

const message = (page: Page) => page.locator('.message.shown');
const play = (page: Page) => page.getByRole('main').getByRole('button', { name: 'Play', exact: true }).first();
const more = (page: Page) => page.getByRole('main').getByRole('button', { name: /^More/ }).first();

async function fillIn(page: Page, server: Navidrome, password = PASSWORD): Promise<void> {
  await page.getByLabel('Address').fill(server.address);
  await page.getByLabel('Name', { exact: true }).fill('mara');
  await page.getByLabel('Password', { exact: true }).fill(password);
  await page.keyboard.press('Enter');
}
async function choose(page: Page): Promise<void> {
  await page.getByRole('radio', { name: /Navidrome/ }).click();
  await page.getByRole('button', { name: 'Sign in' }).click();
}
/** Signs in and opens an album. */
async function openAlbum(page: Page, server: Navidrome): Promise<void> {
  await page.goto('/albums');
  await choose(page);
  await fillIn(page, server);
  await page.getByRole('link', { name: 'Albums' }).click();
  await page.getByRole('link', { name: /^Second, Somebody/ }).click();
  await expect(page.getByText('Second 4')).toBeVisible();
}

test('signing in says what is wrong', async ({ page, server }) => {
  await page.goto('/');
  await choose(page);
  const alert = page.getByRole('dialog').getByRole('alert');
  await page.keyboard.press('Enter');
  await fillIn(page, server, 'something else');
  await expect(alert).toHaveText('Name or password isn’t right');
  await expect(page.getByLabel('Password', { exact: true })).toBeFocused();
  // What is wrong is said until something is changed.
  await page.keyboard.press('x');
  await expect(alert).toHaveText('');
  server.become('closed');
  await fillIn(page, server);
  await expect(alert).toHaveText(/doesn’t let this website in/);
  server.become('gone');
  await fillIn(page, server);
  await expect(alert).toHaveText(/can’t be reached|No server found/, { timeout: 30_000 });
  server.become('ok');
  await fillIn(page, server);
  await expect(page.getByRole('dialog')).toBeHidden();
  await expect(page.getByRole('link', { name: 'Albums' })).toBeVisible();
});

test('without its server, what is on the device still plays', async ({ page, server }) => {
  await openAlbum(page, server);
  await more(page).click();
  await page.getByRole('menuitem', { name: 'Download' }).click();
  await expect(message(page)).toHaveText(/“Second” is downloading/);
  await expect(async () => {
    await more(page).click();
    await expect(page.getByRole('menuitem', { name: 'On device' })).toBeVisible({ timeout: 500 });
  }).toPass();
  await page.keyboard.press('Escape');
  server.become('gone');
  await page.reload();
  await expect(page.getByRole('link', { name: 'No connection' })).toBeVisible({ timeout: 20_000 });
  await play(page).click();
  await expect(page).toHaveTitle('Second 1, Somebody');
  await expect(player(page).getByText(/^0:(0[1-9]|1\d)$/)).toBeVisible();
  // This one is not here.
  await page.getByRole('link', { name: 'Albums' }).click();
  await page.getByRole('link', { name: /^Third, Somebody/ }).click();
  await expect(page.getByText('Third 1')).toBeVisible();
  await expect(page.locator('.track.away')).toHaveCount(4);
  await play(page).click();
  await expect(message(page)).toHaveText(/Navidrome can’t be reached/);
  server.become('ok');
  await message(page).getByRole('button', { name: 'Try again' }).click();
  await expect(page).toHaveTitle('Third 1, Somebody');
  await expect(page.getByRole('link', { name: 'No connection' })).toBeHidden();
  await expect(player(page).getByText(/^0:(0[1-9]|1\d)$/)).toBeVisible({ timeout: 20_000 });
});

test('a server that no longer knows the password asks for it once', async ({ page, server, browserName }) => {
  await openAlbum(page, server);
  server.become('refuses');
  await saved(page, browserName);
  await page.reload();
  await message(page).getByRole('button', { name: 'Sign in' }).click();
  await expect(page.getByLabel('Address')).toHaveValue(server.address);
  await expect(page.getByLabel('Name', { exact: true })).toHaveValue('mara');
  await expect(page.getByLabel('Password', { exact: true })).toBeFocused();
  server.become('ok');
  await page.keyboard.type(PASSWORD);
  await page.keyboard.press('Enter');
  await expect(page.getByRole('dialog')).toBeHidden();
  await page.getByRole('link', { name: 'Settings' }).click();
  await expect(page.getByText(server.address).first()).toBeVisible();
  await page.getByRole('button', { name: 'Sign out' }).click();
  await page.getByRole('dialog').getByRole('button', { name: 'Sign out' }).click();
  await expect(page.getByRole('heading', { name: /Where is/ })).toBeVisible();
});

test('a folder that is removed can be taken back', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('link', { name: 'Settings' }).click();
  const folder = page.getByRole('button', { name: 'Remove music' });
  await folder.click();
  await expect(folder).toBeHidden();
  await message(page).getByRole('button', { name: 'Undo' }).click();
  await expect(folder).toBeVisible();
  await folder.click();
  await expect(message(page)).toHaveText(/removed/);
  // The app is closed before the message has gone.
  await page.reload();
  await expect(page.getByRole('button', { name: 'Add folder' })).toBeVisible();
  await expect(folder).toBeHidden();
  await page.getByRole('link', { name: 'Albums' }).click();
  await expect(page.getByRole('heading', { name: 'No music found' })).toBeVisible({ timeout: 20_000 });
});

test('after a reload the folder is chosen again, and what was to be played plays', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('link', { name: /, Autumn River/ }).first().click();
  await expect(play(page)).toBeVisible();
  await page.reload();
  const choose = page.getByRole('button', { name: 'Choose again' });
  await expect(choose).toBeVisible();
  // Put off, it comes back when it is needed.
  await page.getByRole('button', { name: 'Close' }).click();
  await expect(choose).toBeHidden();
  await play(page).click();
  await expect(choose).toBeVisible();
  const chooser = page.waitForEvent('filechooser');
  await choose.click();
  await (await chooser).setFiles(music);
  await expect(choose).toBeHidden({ timeout: 20_000 });
  await expect(player(page).getByText(/^0:0\d$/).first()).toBeVisible();
  await expect(page).not.toHaveTitle(/^Sotto$/);
  await expect(player(page).getByRole('button', { name: 'Pause' })).toBeVisible();
});

test('a browser that remembers the folder asks once, and then plays', async ({ page, browserName, context }, info) => {
  test.skip(browserName !== 'chromium', 'only Chromium remembers folders');
  // A folder in the private storage of the browser takes the place of one that a person would choose.
  await context.addInitScript(() => {
    Object.assign(window, { showDirectoryPicker: async () => (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true }) });
    const answer = () => Promise.resolve(sessionStorage.getItem('answer') ?? 'prompt');
    Object.assign(FileSystemDirectoryHandle.prototype, {
      queryPermission: answer,
      requestPermission: () => { sessionStorage.setItem('asked', String(Number(sessionStorage.getItem('asked')) + 1)); return answer(); },
    });
  });
  const album = path.join(music, readdirSync(music)[0]!, readdirSync(path.join(music, readdirSync(music)[0]!))[0]!);
  const files = readdirSync(album).map((name) => [name, readFileSync(path.join(album, name)).toString('base64')] as const);
  const answer = (says: string) => page.evaluate((says) => sessionStorage.setItem('answer', says), says);
  await page.goto('/');
  await page.evaluate(async (files) => {
    const folder = await (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true });
    for (const [name, data] of files) {
      const file = await (await folder.getFileHandle(name, { create: true })).createWritable();
      await file.write(Uint8Array.from(atob(data), (letter) => letter.charCodeAt(0)));
      await file.close();
    }
  }, files);
  await answer('granted');
  await page.getByRole('button', { name: 'Choose a folder' }).click();
  await page.getByRole('link', { name: 'Albums' }).click();
  await page.getByRole('list', { name: 'Albums' }).getByRole('link').first().click();
  await expect(play(page)).toBeEnabled();
  // Allowed for good: nothing is asked.
  await page.reload();
  await expect(play(page)).toBeEnabled();
  await expect(page.getByRole('button', { name: 'Allow' })).toBeHidden();
  await answer('prompt');
  await page.reload();
  const allow = page.getByRole('button', { name: 'Allow' });
  await expect(allow).toBeVisible();
  // The user closes the question of the browser: one question for one press, whatever is in the queue.
  await play(page).click();
  await expect.poll(() => page.evaluate(() => sessionStorage.getItem('asked'))).toBe('1');
  await page.waitForTimeout(1200);
  expect(await page.evaluate(() => sessionStorage.getItem('asked'))).toBe('1');
  await answer('granted');
  await play(page).click();
  await expect(allow).toBeHidden();
  await expect(player(page).getByRole('button', { name: 'Pause' })).toBeVisible();
  // On Linux, Chromium leaves out some names in such a folder. Chosen again as files, all of them are there.
  const copy = info.outputPath('My music'), readAll = page.getByRole('button', { name: 'Read all files' });
  cpSync(album, copy, { recursive: true });
  await page.getByRole('link', { name: 'Settings' }).click();
  await chooseFolder(page, 'Read all files', copy);
  await expect(readAll).toBeHidden();
  await expect(page.getByText('My music', { exact: true })).toHaveCount(1);
});

test('the equaliser and the look stay as they were set', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('link', { name: 'Settings' }).click();
  await page.getByRole('radio', { name: 'Sound' }).click();
  const band = page.getByRole('slider', { name: /^1/ }).first();
  await band.focus();
  for (let i = 0; i < 3; i++) await page.keyboard.press('ArrowUp');
  await expect(band).toHaveAttribute('aria-valuenow', '3');
  await page.getByRole('radio', { name: 'Look' }).click();
  await page.getByRole('radio', { name: 'Light' }).click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'light');
  await page.reload();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'light');
  await page.getByRole('radio', { name: 'Sound' }).click();
  await expect(band).toHaveAttribute('aria-valuenow', '3');
});

import { expect, openLibrary, player, test as base } from './app.ts';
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

test('a server that no longer knows the password asks for it once', async ({ page, server }) => {
  await openAlbum(page, server);
  server.become('refuses');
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
  await page.getByRole('link', { name: 'Albums' }).click();
  await expect(page.getByRole('heading', { name: 'No music found' })).toBeVisible({ timeout: 20_000 });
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

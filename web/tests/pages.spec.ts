import { readdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { ALBUMS, albums, expect, openLibrary, player, test, top } from './app.ts';
import { music } from './music.ts';

test('only the covers near the screen exist, and going back finds the place again', async ({ page }) => {
  await openLibrary(page);
  const first = await albums(page).getByRole('link', { name: /./ }).first().getAttribute('href');
  await page.locator('.scroll').evaluate((scroll) => { scroll.scrollTop = 4000; });
  await expect.poll(() => top(page)).toBe(4000);
  expect(await albums(page).count()).toBeLessThan(ALBUMS / 2);
  await expect(albums(page).getByRole('link', { name: /./ }).first()).not.toHaveAttribute('href', first!); // the rows there are drawn
  await albums(page).nth(12).getByRole('link').first().focus(); // brings it into view
  const before = await top(page);
  await page.keyboard.press('Enter');
  await expect(page).toHaveURL(/\/album\/\d+$/);
  await expect.poll(() => top(page)).toBe(0);
  await page.goBack();
  await expect(page).toHaveURL(/\/albums$/);
  await expect.poll(() => top(page)).toBe(before);
});

test('the arrow keys go through the covers', async ({ page }) => {
  await openLibrary(page);
  const link = (at: number) => page.locator(`[data-index="${at}"]`).getByRole('link').first();
  await link(0).focus();
  await page.keyboard.press('ArrowRight');
  await expect(link(1)).toBeFocused();
  await page.keyboard.press('End');
  await expect(link(ALBUMS - 1)).toBeFocused();
  await expect(link(ALBUMS - 1)).toBeInViewport();
  await page.keyboard.press('Home');
  await expect(link(0)).toBeFocused();
});

test('sorts and finds', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('button', { name: /^Sort/ }).click();
  await page.getByRole('menuitemradio', { name: 'Title' }).click();
  await expect(page.getByRole('button', { name: 'Sort: Title' })).toBeVisible();
  await page.getByRole('button', { name: 'Find in albums' }).click();
  await page.keyboard.type('autumn');
  await expect(page.locator('header')).not.toContainText(`${ALBUMS} albums`);
  await expect(albums(page).first()).toContainText('Autumn');
  await page.keyboard.press('Escape');
  await expect(page.locator('header')).toContainText(`${ALBUMS} albums`);
});

test('a second tab says so and can take over', async ({ page, context }) => {
  await openLibrary(page);
  const other = await context.newPage();
  await other.goto('/albums');
  await expect(other.getByRole('heading')).toHaveText('Sotto is already open in another tab');
  await other.getByRole('button', { name: 'Use it here' }).click();
  await expect(albums(other).first()).toBeVisible();
  await expect(page.getByRole('heading')).toHaveText('Sotto is already open in another tab');
  // And back again, with a library that works.
  await page.getByRole('button', { name: 'Use it here' }).click();
  await albums(page).first().getByRole('link').first().click();
  await expect(page).toHaveURL(/\/album\/\d+$/);
  await expect(other.getByRole('heading')).toHaveText('Sotto is already open in another tab');
});

test('the library is there after a reload', async ({ page }) => {
  await openLibrary(page);
  await albums(page).first().getByRole('link').first().click();
  const heading = page.getByRole('heading', { level: 1 });
  await expect(heading).not.toHaveText('Albums');
  const title = await heading.textContent();
  await page.reload();
  await expect(heading).toHaveText(title!);
  // The browser has forgotten the folder, because it was chosen in an ordinary field.
  await expect(page.getByRole('button', { name: 'Choose again' })).toBeVisible();
});

test('a folder that the browser remembers plays again after a reload', async ({ page, browserName }) => {
  test.skip(browserName !== 'chromium', 'only Chromium remembers folders');
  // The window of the system for choosing a folder cannot be used in a test. A folder in the private storage of the page has the same kind of handle.
  const album = path.join(music, readdirSync(music)[0]!, readdirSync(path.join(music, readdirSync(music)[0]!))[0]!);
  const files = readdirSync(album).map((name) => [name, readFileSync(path.join(album, name)).toString('base64')] as const);
  await page.addInitScript(() => {
    Object.assign(window, { showDirectoryPicker: async () => (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true }) });
  });
  await page.goto('/albums');
  await page.evaluate(async (all) => {
    const folder = await (await navigator.storage.getDirectory()).getDirectoryHandle('My music', { create: true });
    for (const [name, data] of all) {
      const out = await (await folder.getFileHandle(name, { create: true })).createWritable();
      await out.write(await (await fetch('data:application/octet-stream;base64,' + data)).blob());
      await out.close();
    }
  }, files);
  await page.getByRole('button', { name: 'Choose a folder' }).click();
  await page.getByRole('link', { name: 'Albums' }).click();
  await expect(albums(page)).toHaveCount(1);
  await page.reload();
  await albums(page).first().getByRole('link').first().click();
  await expect(page.getByRole('heading', { level: 1 })).not.toHaveText('Albums');
  await page.getByRole('button', { name: 'Play', exact: true }).first().click();
  await expect(player(page).getByRole('slider', { name: 'Position' })).not.toHaveAttribute('aria-valuenow', '0');
  await expect(page.getByRole('button', { name: 'Choose again' })).toHaveCount(0);
});

test.describe('in a narrow window', () => {
  test.use({ size: { width: 900, height: 700 } });

  test('the bar of icons leads to the playlists', async ({ page }) => {
    await openLibrary(page);
    const bar = page.getByRole('navigation').first();
    await expect(bar.getByRole('link', { name: 'Playlists' })).toBeVisible();
    await expect(bar.getByRole('button', { name: 'Search' })).toBeVisible();
    await page.setViewportSize({ width: 1280, height: 700 });
    await expect(bar.getByRole('link', { name: 'Playlists' })).toBeHidden();
  });
});

test.describe('on a phone', () => {
  test.use({ size: { width: 390, height: 844 } });

  test('has tabs and a small player', async ({ page }) => {
    await openLibrary(page);
    await expect(page.getByRole('heading', { level: 1 })).toHaveText('Library');
    await albums(page).first().getByRole('link').first().click();
    await expect(page.getByRole('button', { name: 'Back' })).toBeVisible();
    await page.locator('[data-row="1"] .title').click();
    await expect(player(page).getByRole('button', { name: 'Pause' })).toBeVisible();
    await page.getByRole('button', { name: 'Back' }).click();
    await expect(page).toHaveURL(/\/albums$/);
    // Nothing is wider than the screen.
    expect(await page.locator('.scroll').evaluate((scroll) => scroll.scrollWidth - scroll.clientWidth)).toBe(0);
  });
});

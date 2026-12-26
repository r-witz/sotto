import { cpSync, mkdtempSync, readdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import type { Page } from '@playwright/test';
import { choose, expect, openLibrary, saved, test } from './app.ts';
import { music } from './music.ts';

const rows = (page: Page) => page.locator('[data-row]');
const title = (page: Page, index: number) => page.locator(`[data-row="${index}"] b`);
const titles = (page: Page) => rows(page).locator('b').allTextContents();

/** Makes a playlist with the ten tracks of the first album. */
async function fill(page: Page, name: string): Promise<string[]> {
  await openLibrary(page);
  await page.locator('[data-index="0"] a').first().click();
  await page.getByRole('button', { name: 'More', exact: true }).click();
  await page.getByRole('menuitem', { name: 'Playlist' }).click();
  await page.getByRole('menuitem', { name: 'New playlist' }).click();
  await expect(page.getByText('Added to New playlist')).toBeVisible();
  await page.goto('/playlists');
  await page.getByRole('list', { name: 'Playlists' }).getByRole('link', { name: 'New playlist' }).click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('New playlist');
  await page.getByRole('button', { name: 'More', exact: true }).click();
  await page.getByRole('menuitem', { name: 'Edit' }).click();
  const field = page.getByRole('textbox', { name: 'Name' });
  await field.fill(name);
  await field.press('Enter');
  await expect(page.getByText(`Renamed to “${name}”`)).toBeVisible();
  await expect(rows(page)).toHaveCount(10);
  return titles(page);
}

test('a new playlist waits for its name', async ({ page }) => {
  await openLibrary(page);
  await page.goto('/playlists');
  await page.getByRole('button', { name: 'New playlist' }).click();
  await expect(page).toHaveURL(/\/playlist\/\d+$/);
  await expect(page.getByRole('textbox', { name: 'Name' })).toBeFocused();
  await page.keyboard.type('Rain');
  await page.keyboard.press('Escape');
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('Rain');
  await expect(page.getByRole('heading', { name: 'No tracks yet' })).toBeVisible();
});

test('the tracks of a playlist change places and leave it, and all of it can be undone', async ({ page }) => {
  const [first, second, third, ...rest] = await fill(page, 'Rain');
  // With the mouse, two rows down.
  const grip = (await rows(page).first().getByRole('button', { name: /^Move/ }).boundingBox())!;
  await page.mouse.move(grip.x + 10, grip.y + 10);
  await page.mouse.down();
  await page.mouse.move(grip.x + 10, grip.y + 60, { steps: 3 });
  await page.mouse.move(grip.x + 10, grip.y + 122, { steps: 3 });
  await page.mouse.up();
  await expect.poll(() => titles(page)).toEqual([second, third, first, ...rest]);
  // With the keyboard, back up. The focus goes with it.
  await page.locator('[data-row="2"]').getByRole('button', { name: /^Move/ }).focus();
  await page.keyboard.press('ArrowUp');
  await expect(title(page, 1)).toHaveText(first!);
  await expect(page.locator('[data-row="1"]').getByRole('button', { name: /^Move/ })).toBeFocused();
  await page.keyboard.press('Control+z');
  await expect(title(page, 2)).toHaveText(first!);
  await page.locator('[data-row="0"]').getByRole('button', { name: /^Remove/ }).click();
  await expect(rows(page)).toHaveCount(9);
  await page.getByRole('button', { name: 'Undo' }).click();
  await expect.poll(() => titles(page)).toEqual([second, third, first, ...rest]);
  await page.getByRole('button', { name: 'Done' }).click();
  await expect(page.getByRole('button', { name: /^Move/ })).toHaveCount(0);
});

test('a track that was found is played and removed at its own place', async ({ page }) => {
  const all = await fill(page, 'Rain');
  await page.keyboard.press('Escape');
  await page.getByRole('button', { name: 'Find in this playlist' }).click();
  await page.keyboard.type(all[6]!);
  await expect(rows(page)).toHaveCount(1);
  await rows(page).first().getByRole('button').first().focus();
  await page.keyboard.press('Delete');
  await expect(page.getByRole('heading', { name: 'No track matches' })).toBeVisible();
  await page.getByRole('searchbox', { name: 'Find in this playlist' }).press('Escape');
  await expect.poll(() => titles(page)).toEqual(all.toSpliced(6, 1));
});

test('a deleted playlist comes back', async ({ page }) => {
  await fill(page, 'Rain');
  await page.keyboard.press('Escape');
  await page.getByRole('button', { name: 'More', exact: true }).click();
  await page.getByRole('menuitem', { name: 'Delete' }).click();
  await expect(page).toHaveURL(/\/playlists$/);
  const tile = page.getByRole('list', { name: 'Playlists' }).getByRole('link', { name: 'Rain' });
  await expect(tile).toHaveCount(0);
  await page.getByRole('button', { name: 'Undo' }).click();
  await expect(tile).toBeVisible();
});

test('a track whose file is gone stays in the playlist, and says so when it is played', async ({ page, browserName }) => {
  const folder = mkdtempSync(path.join(tmpdir(), 'sotto-music-')), album = 'River Autumn 0/River Stone 0';
  cpSync(path.join(music, album), path.join(folder, album), { recursive: true });
  await page.goto('/albums');
  await choose(page, 'Choose a folder', folder);
  await page.getByRole('link', { name: 'Albums', exact: true }).click(); // the app shows Home then
  await page.locator('[data-index="0"] a').first().click();
  await expect(rows(page)).toHaveCount(10); // all files are read
  await page.getByRole('button', { name: 'More', exact: true }).click();
  await page.getByRole('menuitem', { name: 'Playlist' }).click();
  await page.getByRole('menuitem', { name: 'New playlist' }).click();
  await expect(page.getByText('Added to New playlist')).toBeVisible();
  rmSync(path.join(folder, album, readdirSync(path.join(folder, album)).sort()[0]!));
  await saved(page, browserName);
  await page.goto('/playlists');
  await choose(page, 'Choose again', folder);
  await page.getByRole('list', { name: 'Playlists' }).getByRole('link', { name: 'New playlist' }).click();
  await expect(rows(page)).toHaveCount(10);
  await expect(page.locator('[data-row="0"] .track')).not.toHaveCSS('opacity', '1');
  await expect(page.locator('[data-row="1"] .track')).toHaveCSS('opacity', '1');
  await page.locator('[data-row="0"] .number').click();
  await expect(page.getByText(`“${await title(page, 0).innerText()}” can’t be found`)).toBeVisible();
  rmSync(folder, { recursive: true });
});

test('the page of an artist leads to albums and similar artists', async ({ page }) => {
  await openLibrary(page);
  await page.goto('/artists');
  await page.getByRole('list', { name: 'Artists' }).getByRole('link').first().click();
  await expect(page).toHaveURL(/\/artist\/\d+$/);
  await expect(page.getByText('4 albums, 40 tracks')).toBeVisible();
  await expect(page.getByRole('list', { name: 'Most played' }).getByRole('listitem')).toHaveCount(5);
  await expect(page.getByRole('list', { name: 'Albums' }).getByRole('listitem')).toHaveCount(4);
  await page.getByRole('main').getByRole('button', { name: 'More', exact: true }).click();
  await expect(page.getByRole('menuitem', { name: 'Pin' })).toBeVisible();
  await page.keyboard.press('Escape');
  const similar = page.getByRole('main').getByRole('list').last().getByRole('link').first(), name = (await similar.getAttribute('aria-label'))!.replace(/, artist$/, '');
  await similar.click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText(name);
});

test.describe('on a phone', () => {
  test.use({ size: { width: 390, height: 844 } });

  test('a finger moves a track at its handle', async ({ page }) => {
    const [first, second, third] = await fill(page, 'Rain');
    const grip = rows(page).first().getByRole('button', { name: /^Move/ }), box = (await grip.boundingBox())!;
    const at = (y: number) => ({ pointerType: 'touch', pointerId: 7, isPrimary: true, bubbles: true, button: 0, clientX: box.x + 9, clientY: box.y + y });
    await expect(grip).toHaveCSS('touch-action', 'none');
    await grip.dispatchEvent('pointerdown', at(9));
    for (const y of [20, 80, 133]) await grip.dispatchEvent('pointermove', at(y));
    await grip.dispatchEvent('pointerup', at(133));
    await expect(title(page, 0)).toHaveText(second!);
    await expect(title(page, 1)).toHaveText(third!);
    await expect(title(page, 2)).toHaveText(first!);
    // A press on it, as a screen reader makes it, asks which way.
    await grip.click();
    await expect(page.getByRole('menuitem')).toHaveText(['Move down']);
    await page.getByRole('menuitem').click();
    await expect(title(page, 1)).toHaveText(second!);
    await expect(page.locator('[data-row="1"]').getByRole('button', { name: /^Move/ })).toBeFocused();
  });
});

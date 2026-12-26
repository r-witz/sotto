import { expect, openLibrary, player, test } from './app.ts';
import type { Page } from '@playwright/test';

const field = (page: Page) => page.getByRole('searchbox', { name: /^(Search|Albums, tracks)/ });
const results = (page: Page, name: string) => page.getByRole('list', { name }).getByRole('listitem');

test('typing finds artists, albums and tracks, and what was opened is a recent search', async ({ page }) => {
  await openLibrary(page);
  await page.keyboard.press('/');
  await expect(field(page)).toBeFocused();
  await expect(page.getByRole('heading', { name: 'Your genres' })).toBeVisible();
  await page.keyboard.type('river autumn 0');
  await expect(page.getByRole('heading', { name: 'Best match' })).toBeVisible();
  await expect(results(page, 'Tracks')).toHaveCount(6);
  await expect(field(page)).toBeFocused();
  await page.getByRole('radio', { name: 'Albums' }).click();
  await expect(results(page, 'Albums')).toHaveCount(4);
  await expect(page.getByRole('heading', { name: 'Best match' })).toHaveCount(0);
  await page.getByRole('radio', { name: 'All' }).click();
  await page.locator('.best .words').click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('River Autumn 0');
  await page.goBack();
  await expect(field(page)).toHaveValue('river autumn 0');
  await page.getByRole('button', { name: 'Clear' }).click();
  await expect(page.getByRole('heading', { name: 'Recent' })).toBeVisible();
  await page.getByRole('button', { name: 'Remove River Autumn 0' }).click();
  await expect(page.getByRole('heading', { name: 'Recent' })).toHaveCount(0);
  await field(page).blur();
  await page.keyboard.press('Control+z');
  await expect(page.getByRole('heading', { name: 'Recent' })).toBeVisible();
  await page.getByRole('button', { name: 'Clear' }).click();
  await expect(page.getByRole('heading', { name: 'Recent' })).toHaveCount(0);
  await field(page).fill('zzxxqq');
  await expect(page.getByRole('heading', { name: 'No results for “zzxxqq”' })).toBeVisible();
});

test('every letter counts, however fast they come', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('searchbox', { name: 'Search' }).click();
  await page.keyboard.type('zzxxqq');
  for (let i = 0; i < 6; i++) await page.keyboard.press('Backspace');
  await page.keyboard.type('stone');
  await expect(results(page, 'Tracks').first()).toContainText(/stone/i);
  await page.keyboard.press('ArrowDown');
  await expect(page.getByRole('radio', { name: 'All' })).toBeFocused();
});

test('a hit in the lyrics starts at its line', async ({ page }) => {
  await openLibrary(page);
  await field(page).fill('lantern');
  const hit = page.getByRole('button', { name: /The lantern keeps burning/ });
  await expect(hit.locator('mark')).toHaveText('lantern');
  await expect(hit).toContainText('0:01');
  await hit.click();
  await expect(player(page)).toContainText('Light North 2');
});

test('the genres are one stop for the Tab key, and Escape leads out of the search', async ({ page }) => {
  await openLibrary(page);
  await page.keyboard.press('Control+k');
  const genres = page.getByRole('main').getByRole('list').first().getByRole('link');
  await expect(genres.first()).toHaveAttribute('href', /genre/); // the page before has links too
  await page.keyboard.press('ArrowDown');
  await expect(genres.first()).toBeFocused();
  await page.keyboard.press('ArrowRight');
  await expect(genres.nth(1)).toBeFocused();
  await page.keyboard.press('Tab');
  await expect(page.getByRole('main').getByRole('list').nth(1).getByRole('link').first()).toBeFocused();
  await page.keyboard.press('Control+k');
  await expect(field(page)).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(field(page)).not.toBeFocused();
  await page.keyboard.press('Escape');
  await expect(page).toHaveURL(/\/albums$/);
});

test('a genre and a decade have a page of their own', async ({ page }) => {
  await openLibrary(page);
  await field(page).click();
  await page.getByRole('link', { name: /^Jazz/ }).click();
  await expect(page).toHaveURL(/\/genre\/\d+$/);
  await expect(field(page)).toHaveValue('Jazz');
  await expect(results(page, 'Jazz').first()).toBeVisible();
  await page.goBack();
  await page.getByRole('link', { name: /^Before 1970/ }).click();
  await expect(page.getByRole('heading', { name: 'Before 1970' })).toBeVisible();
});

for (const [name, size] of [['a narrow window', { width: 900, height: 760 }], ['a phone', { width: 390, height: 844 }]] as const) {
  test.describe('in ' + name, () => {
    test.use({ size });
    test('the field is on the page', async ({ page }) => {
      await openLibrary(page);
      if (size.width > 760) {
        await page.getByRole('button', { name: 'Search' }).click();
        await expect(field(page)).toBeFocused();
        await field(page).blur();
        await page.getByRole('button', { name: 'Search' }).click();
        await expect(field(page)).toBeFocused();
      } else await page.getByRole('link', { name: 'Search' }).click();
      await field(page).fill('river autumn 0');
      await expect(page.getByRole('heading', { name: 'Best match' })).toBeVisible();
    });
  });
}

import { ALBUMS, albums, expect, openLibrary, test, top } from './app.ts';

test('the artists have a page of their own, which remembers its order', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('link', { name: 'Artists' }).click();
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('Artists');
  const artists = page.getByRole('list', { name: 'Artists' }).getByRole('listitem');
  await expect(artists.first()).toContainText(/\d+ albums?$/);
  await page.getByRole('button', { name: 'Sort: Name' }).click();
  await page.getByRole('menuitemradio', { name: 'Most albums' }).click();
  await page.reload();
  await expect(page.getByRole('button', { name: 'Sort: Most albums' })).toBeVisible();
  await page.getByRole('link', { name: 'Albums', exact: true }).click();
  await expect(page.getByRole('button', { name: 'Sort: Recently added' })).toBeVisible();
});

test('letters and page keys go through a grid', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('button', { name: /^Sort/ }).click();
  await page.getByRole('menuitemradio', { name: 'Title' }).click();
  // A letter that comes before the new order counts as well.
  await page.locator('[data-index="0"] a').first().focus();
  await page.keyboard.press('t');
  await expect.poll(() => page.evaluate(() => document.activeElement?.getAttribute('aria-label'))).toMatch(/^(The )?T/);
  const focused = () => page.evaluate(() => document.activeElement?.closest<HTMLElement>('[data-index]')?.dataset.index);
  await page.keyboard.press('Home');
  await expect.poll(focused).toBe('0');
  await page.keyboard.press('PageDown');
  await expect.poll(async () => Number(await focused())).toBeGreaterThan(5);
  await page.keyboard.press('PageUp');
  await expect.poll(focused).toBe('0');
  await page.keyboard.press('s');
  await expect.poll(() => page.evaluate(() => document.activeElement?.getAttribute('aria-label'))).toMatch(/^(The )?S/);
});

test('the scroll bar names the place while it is held', async ({ page }) => {
  await openLibrary(page);
  await page.getByRole('button', { name: /^Sort/ }).click();
  await page.getByRole('menuitemradio', { name: 'Title' }).click();
  await expect(albums(page).first()).toBeVisible();
  const thumb = (await page.locator('.thumb').boundingBox())!;
  await page.mouse.move(thumb.x + 8, thumb.y + 10);
  await expect(page.locator('.thumb')).toHaveCSS('opacity', '1');
  await page.mouse.down();
  await page.mouse.move(thumb.x + 8, thumb.y + 200, { steps: 4 });
  await expect(page.locator('.bubble')).toHaveText(/^.$/);
  expect(await top(page)).toBeGreaterThan(1000);
  await page.mouse.move(thumb.x + 8, 790);
  await expect(albums(page).last()).toBeVisible();
  await expect(page.locator(`[data-index="${ALBUMS - 1}"]`)).toBeInViewport();
  await page.mouse.up();
  await expect(page.locator('.bubble')).toHaveCount(0);
});

test('a new playlist opens its page', async ({ page }) => {
  await openLibrary(page);
  await page.goto('/playlists');
  await page.getByRole('button', { name: 'New playlist' }).click();
  await expect(page).toHaveURL(/\/playlist\/\d+$/);
});

test.describe('on a phone', () => {
  test.use({ size: { width: 390, height: 844 } });

  test('the tabs of the library change the page, and the tools stay in reach', async ({ page }) => {
    await openLibrary(page);
    await page.locator('.scroll').evaluate((scroll) => { scroll.scrollTop = 3000; });
    await expect(page.getByRole('searchbox', { name: 'Find in albums' })).toBeInViewport({ ratio: 1 });
    await page.getByRole('radio', { name: 'Artists' }).click();
    await expect(page.getByRole('list', { name: 'Artists' })).toBeVisible();
    await page.getByRole('searchbox', { name: 'Find in artists' }).fill('zzzz');
    await expect(page.getByRole('heading', { name: 'No artists here' })).toBeVisible();
    await page.getByRole('button', { name: 'Clear' }).click();
    await expect(page.getByRole('list', { name: 'Artists' })).toBeVisible();
  });
});

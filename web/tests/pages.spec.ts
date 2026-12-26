import { ALBUMS, albums, expect, openLibrary, player, test, top } from './app.ts';

test('only the covers near the screen exist, and going back finds the place again', async ({ page }) => {
  await openLibrary(page);
  await page.locator('.scroll').evaluate((scroll) => { scroll.scrollTop = 4000; });
  await expect.poll(() => top(page)).toBe(4000);
  expect(await albums(page).count()).toBeLessThan(ALBUMS / 2);
  const tile = albums(page).filter({ has: page.locator(':visible') }).nth(12);
  await tile.getByRole('link').first().focus(); // brings it into view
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
  await expect(page.getByRole('button', { name: 'Choose folders' })).toBeVisible();
});

test.describe('in a narrow window', () => {
  test.use({ size: { width: 900, height: 700 } });

  test('the bar of icons leads to the playlists', async ({ page }) => {
    await openLibrary(page);
    const bar = page.getByRole('navigation').first();
    await expect(bar.getByRole('link', { name: 'Playlists' })).toBeVisible();
    await expect(bar.getByRole('link', { name: 'Search' })).toBeVisible();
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

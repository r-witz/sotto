import { albums, expect, openLibrary, player, test } from './app.ts';

test.beforeEach(async ({ page }) => {
  await openLibrary(page);
  await albums(page).first().getByRole('link').first().click();
  await expect(page.getByRole('heading', { level: 1 })).not.toHaveText('Albums');
});

test('plays an album and shows where it is', async ({ page }) => {
  await page.getByRole('button', { name: 'Play', exact: true }).first().click();
  await expect(player(page).getByRole('button', { name: 'Pause' })).toBeVisible();
  await expect(player(page).getByRole('slider', { name: 'Position' })).not.toHaveAttribute('aria-valuenow', '0');
  const title = await player(page).locator('.title').textContent();
  await expect.poll(() => page.evaluate(() => navigator.mediaSession.metadata?.title)).toBe(title);
  await player(page).getByRole('button', { name: 'Next', exact: true }).click();
  await expect(player(page).locator('.title')).not.toHaveText(title!);
  await player(page).getByRole('button', { name: 'Pause' }).click();
  await expect(player(page).getByRole('button', { name: 'Play', exact: true })).toBeVisible();
});

test('the position follows the pointer and the keys', async ({ page }) => {
  await page.getByRole('button', { name: /^Play .+/ }).nth(2).click();
  await player(page).getByRole('button', { name: 'Pause' }).click();
  const slider = player(page).getByRole('slider', { name: 'Position' }), box = (await slider.boundingBox())!;
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
  await expect(slider).toHaveAttribute('aria-valuenow', '50');
  await slider.press('ArrowLeft');
  await expect(slider).toHaveAttribute('aria-valuenow', '0');
});

test('shuffle, repeat, the heart and the volume keep what they are set to', async ({ page }) => {
  await page.getByRole('button', { name: 'Play', exact: true }).first().click();
  const bar = player(page);
  await bar.getByRole('button', { name: 'Shuffle' }).click();
  await expect(bar.getByRole('button', { name: 'Shuffle' })).toHaveAttribute('aria-pressed', 'true');
  await bar.getByRole('button', { name: 'Repeat: off' }).click();
  await bar.getByRole('button', { name: 'Repeat: whole queue' }).click();
  await expect(bar.getByRole('button', { name: 'Repeat: this track' })).toBeVisible();
  await bar.getByRole('button', { name: 'Like', exact: true }).click();
  await expect(bar.getByRole('button', { name: 'Liked' })).toHaveAttribute('aria-pressed', 'true');
  await bar.getByRole('button', { name: 'Mute' }).click();
  await expect(bar.getByRole('slider', { name: 'Volume' })).toHaveAttribute('aria-valuetext', '0%');
  await bar.getByRole('button', { name: 'Unmute' }).click();
  await expect(bar.getByRole('slider', { name: 'Volume' })).toHaveAttribute('aria-valuetext', '100%');
});

test('a change can be undone', async ({ page }) => {
  await page.getByRole('button', { name: 'More', exact: true }).click();
  await page.getByRole('menuitem', { name: 'Playlist' }).click();
  await page.getByRole('menuitem', { name: 'New playlist' }).click();
  const link = page.getByRole('link', { name: 'New playlist' });
  await link.click();
  await expect(page.getByText(/^10 tracks/)).toBeVisible();
  await page.getByRole('status').getByRole('button', { name: 'Undo' }).click();
  await expect(page.getByText('No tracks yet')).toBeVisible();
});

test('a menu works with the keyboard and gives the focus back', async ({ page }) => {
  const more = page.getByRole('button', { name: 'More', exact: true });
  await more.focus();
  await page.keyboard.press('Enter');
  await expect(page.getByRole('menu')).toBeFocused();
  await page.keyboard.press('ArrowDown');
  await expect(page.getByRole('menuitem', { name: 'Pin' })).toBeFocused();
  await page.keyboard.press('End');
  await expect(page.getByRole('menuitem', { name: 'Add to queue' })).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(page.getByRole('menu')).toHaveCount(0);
  await expect(more).toBeFocused();
});

test('the menu of the output says what happens to the sound', async ({ page }) => {
  await page.getByRole('button', { name: 'Play', exact: true }).first().click();
  await player(page).getByRole('button', { name: /^Output/ }).click();
  await expect(page.getByRole('menu', { name: 'Output and quality' })).toContainText('From Local files');
});

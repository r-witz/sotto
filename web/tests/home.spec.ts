import type { Page } from '@playwright/test';
import { expect, openLibrary, test } from './app.ts';

const main = (page: Page) => page.locator('.scroll');
const names = (page: Page, list: string) => main(page).getByRole('list', { name: list }).getByRole('link').allTextContents().then((all) => all.map((name) => name.trim()));
const pins = (page: Page) => page.locator('.pin b').allTextContents();

/** Plays a few albums, so that there is something in Recent. The last one goes on playing. */
async function play(page: Page, count: number): Promise<string[]> {
  const played: string[] = [];
  for (let i = 0; i < count; i++) {
    await page.getByRole('link', { name: 'Albums', exact: true }).click(); // not a reload: the folder would have to be chosen again
    await page.getByRole('list', { name: 'Albums' }).getByRole('listitem').nth(i).getByRole('link').first().click();
    await expect(main(page).getByRole('heading', { level: 1 })).not.toHaveText('Albums');
    played.push((await main(page).getByRole('heading', { level: 1 }).textContent())!);
    await main(page).getByRole('button', { name: 'Play', exact: true }).first().click();
    await expect(page.getByRole('region', { name: 'Player' }).getByRole('button', { name: 'Pause' })).toBeVisible();
  }
  return played;
}
async function pin(page: Page, count: number): Promise<void> {
  await page.getByRole('button', { name: 'Pin something' }).click();
  for (let i = 0; i < count; i++) await page.getByRole('dialog').getByRole('checkbox', { checked: false }).filter({ hasNotText: 'Liked tracks' }).first().click();
  await page.keyboard.press('Escape');
  await expect(page.getByRole('dialog')).toHaveCount(0);
}

test.beforeEach(async ({ page }) => {
  await openLibrary(page);
});

test('the first day offers the library, and later what was played', async ({ page }) => {
  await page.getByRole('link', { name: 'Home' }).click();
  await expect(main(page).getByRole('heading', { name: 'From your library' })).toBeVisible();
  await expect(main(page).getByRole('heading', { name: 'Your artists' })).toBeVisible();
  await expect(page.getByRole('button', { name: 'Edit Home' })).toHaveCount(0);
  await page.getByRole('button', { name: 'Shuffle all' }).click();
  await expect(page.getByRole('region', { name: 'Player' }).getByRole('button', { name: 'Pause' })).toBeVisible();
  const played = await play(page, 3);
  await page.getByRole('link', { name: 'Home' }).click();
  await expect(main(page).getByRole('heading', { name: 'Recently added' })).toBeVisible();
  // What plays now is not among them.
  expect(await names(page, 'Recent')).toEqual([played[1], played[0]]);
});

test('pins are chosen, taken away and brought back', async ({ page }) => {
  await play(page, 3);
  await page.getByRole('link', { name: 'Home', exact: true }).click();
  await pin(page, 3);
  await expect(main(page).getByRole('heading', { name: 'Pinned' })).toBeVisible();
  await expect(main(page).getByRole('list', { name: 'Pinned' }).getByRole('link')).toHaveCount(3);
  const before = await names(page, 'Pinned');
  await main(page).getByRole('list', { name: 'Pinned' }).getByRole('link').first().click({ button: 'right' });
  await page.getByRole('menuitem', { name: 'Pinned' }).click();
  await expect.poll(() => names(page, 'Pinned')).toEqual(before.slice(1));
  await page.getByRole('button', { name: 'Undo' }).click();
  await expect.poll(() => names(page, 'Pinned')).toEqual(before);
});

test('there are nine pins at most', async ({ page }) => {
  await play(page, 2);
  await page.getByRole('link', { name: 'Home', exact: true }).click();
  await pin(page, 9);
  await page.getByRole('button', { name: 'Edit Home' }).click();
  await expect(page.locator('.pin')).toHaveCount(9);
  await expect(page.getByRole('button', { name: 'Pin something' })).toHaveCount(0);
});

test('Home is edited with the mouse and with the keyboard', async ({ page }) => {
  await play(page, 2);
  await page.getByRole('link', { name: 'Home', exact: true }).click();
  await pin(page, 3);
  // Now there is a playlist. It is not pinned, because Home does not show the same thing twice.
  await page.getByRole('region', { name: 'Player' }).getByRole('button', { name: 'Like', exact: true }).click();
  await page.getByRole('button', { name: 'Edit Home' }).click();
  await expect(page.locator('.pin')).toHaveCount(3);
  const [a, b, c] = await pins(page);

  const from = (await page.locator('.pin').first().boundingBox())!, to = (await page.locator('.pin').nth(2).boundingBox())!;
  await page.mouse.move(from.x + 40, from.y + 90);
  await page.mouse.down();
  await page.mouse.move(to.x + 40, to.y + 90, { steps: 6 });
  await page.mouse.up();
  expect(await pins(page)).toEqual([b, c, a]);
  await page.keyboard.press('ArrowLeft');
  expect(await pins(page)).toEqual([b, a, c]);
  await page.keyboard.press('Delete');
  await expect.poll(() => pins(page)).toEqual([b, c]);

  const sections = main(page).locator('section:has(.grip) h2'), playlists = page.getByRole('switch', { name: 'Show Your playlists' });
  await expect(sections).toContainText(['Recently added', 'Your playlists']); // others may be there too
  await expect(playlists).toHaveAttribute('aria-checked', 'false'); // the sidebar has them already
  await playlists.click();
  for (let i = 0; i < 4; i++) await page.getByRole('button', { name: /^Move Your playlists/ }).press('ArrowUp');
  await expect(sections).toContainText(['Your playlists', 'Recently added']);
  await expect(page.getByRole('button', { name: /^Move Your playlists/ })).toBeFocused();

  await page.keyboard.press('Escape');
  await expect(page.getByRole('button', { name: 'Edit Home' })).toBeVisible();
  expect(await names(page, 'Pinned')).toEqual([b, c]);
  await page.reload();
  await expect(main(page).getByRole('heading', { level: 2 })).toContainText(['Pinned', 'Your playlists', 'Recently added']);
});

import type { Page } from '@playwright/test';
import { albums, expect, openLibrary, player, test } from './app.ts';

const panel = (page: Page) => page.getByRole('complementary', { name: 'Up next and lyrics' });
const large = (page: Page) => page.getByRole('region', { name: 'Now playing' });
const rows = (page: Page) => page.getByRole('list', { name: 'Up next' }).getByRole('listitem').locator('b');

/** Plays the first album, whose tracks after the first come next. */
async function play(page: Page): Promise<string[]> {
  await openLibrary(page);
  await albums(page).first().getByRole('link').first().click();
  await page.locator('.scroll').getByRole('button', { name: 'Play', exact: true }).click();
  await expect(player(page).getByRole('button', { name: 'Pause' })).toBeVisible();
  return page.locator('.track b').allTextContents();
}

test.describe('on a wide window', () => {
  test('the panel shows what comes next, and it can be changed', async ({ page }) => {
    const [, ...next] = await play(page);
    await player(page).getByRole('button', { name: 'Pause' }).click(); // the tracks are short, and the next one must not begin meanwhile
    await page.keyboard.press('q');
    await expect(rows(page)).toHaveText(next);
    const [a, b, c, ...rest] = next;

    await panel(page).getByRole('button', { name: `Remove ${a}` }).click();
    await expect(rows(page)).toHaveText([b!, c!, ...rest]);
    await page.getByRole('button', { name: 'Undo' }).click();
    await expect(rows(page)).toHaveText(next);

    const grip = panel(page).getByRole('button', { name: /^Move / }).first(), box = (await grip.boundingBox())!, row = (await panel(page).getByRole('listitem').first().boundingBox())!;
    await page.mouse.move(box.x + 10, box.y + 10);
    await page.mouse.down();
    await page.mouse.move(box.x + 10, box.y + 10 + row.height * 1.8, { steps: 6 });
    await page.mouse.up();
    await expect(rows(page)).toHaveText([b!, c!, a!, ...rest]);
    await page.keyboard.press('Control+z');
    await expect(rows(page)).toHaveText(next);

    await panel(page).getByRole('button', { name: /^Move / }).first().press('ArrowDown');
    await expect(rows(page)).toHaveText([b!, a!, c!, ...rest]);
    await expect(panel(page).getByRole('button', { name: `Move ${a}. Use the arrow keys` })).toBeFocused();
    await page.keyboard.press('Delete');
    await expect(rows(page)).toHaveText([b!, c!, ...rest]);

    await rows(page).nth(1).click({ button: 'right' });
    await page.getByRole('menuitem', { name: 'Remove from queue' }).click();
    await expect(rows(page)).toHaveText([b!, ...rest]);
    await page.keyboard.press('Control+z');
    await expect(rows(page)).toHaveText([b!, c!, ...rest]);

    await panel(page).getByRole('button', { name: 'Clear' }).click();
    await expect(panel(page).getByText('Nothing up next')).toBeVisible();
    await page.keyboard.press('Control+z');
    await expect(rows(page)).toHaveText([b!, c!, ...rest]);
    await panel(page).getByRole('button', { name: `Play ${c}` }).click();
    await expect(player(page).locator('b').first()).toHaveText(c!);
    await page.keyboard.press('q');
    await expect(rows(page)).toHaveCount(0);
  });

  test('the large player opens over the page and Back closes it', async ({ page }) => {
    const [first, second] = await play(page), { pathname } = new URL(page.url());
    await player(page).getByRole('button', { name: 'Open player' }).click();
    await expect(large(page).getByRole('heading', { level: 1 })).toHaveText(first!);
    await expect(page).toHaveURL(/\/now$/);
    await page.keyboard.press('n');
    await expect(large(page).getByRole('heading', { level: 1 })).toHaveText(second!);
    await page.keyboard.press('q');
    await expect(rows(page).first()).toBeVisible();
    await page.keyboard.press('l');
    await expect(rows(page)).toHaveCount(0);
    await page.goBack();
    await expect(large(page)).toHaveCount(0);
    expect(new URL(page.url()).pathname).toBe(pathname);
    await page.keyboard.press('f');
    await expect(large(page)).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(large(page)).toHaveCount(0);
    await expect(page).toHaveURL(new RegExp(pathname + '$'));
  });
});

test.describe('on a phone', () => {
  test.use({ size: { width: 390, height: 844 } });

  test('a tap on the small player opens the large one, and a pull closes it', async ({ page }) => {
    const [first, second] = await play(page);
    const small = player(page).getByRole('button', { name: first! }), box = (await small.boundingBox())!;
    await page.mouse.move(box.x + 200, box.y + 30);
    await page.mouse.down();
    await page.mouse.move(box.x + 110, box.y + 30, { steps: 6 });
    await page.mouse.up();
    await expect(player(page).getByRole('button', { name: second! })).toBeVisible();
    await expect(large(page)).toHaveCount(0); // the swipe was not a tap
    await player(page).getByRole('button', { name: second! }).click();
    await expect(large(page).getByRole('heading', { level: 1 })).toHaveText(second!);
    await large(page).getByRole('button', { name: /left$|^Last track$/ }).click();
    await expect(rows(page).first()).toBeVisible();
    await page.waitForTimeout(400); // it has moved in
    await page.mouse.move(195, 30);
    await page.mouse.down();
    await page.mouse.move(195, 190, { steps: 8 });
    await page.mouse.up();
    await expect(large(page)).toHaveCount(0);
  });
});

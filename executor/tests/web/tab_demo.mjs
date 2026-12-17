// node executor/tests/web/tab_demo.mjs DIR IMAGE [SHOTS]
// Exercise the actual 68k desk with mouse and keyboard. No host launch requests.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { launch, newPage, request, until } from './harness.mjs';
import { startStatic } from './static.mjs';

const [dir, image, shots] = process.argv.slice(2);
const name = path.basename(image);
const server = await startStatic(dir, { images: path.dirname(image), include: [name] });
const browser = await launch();
const page = await newPage(browser, { log: false });
const screen = page.locator('#screen');

async function click(x, y) {
    const b = await screen.boundingBox();
    await page.mouse.click(b.x + b.width * x / 640, b.y + b.height * y / 480, { delay: 100 });
    await page.waitForTimeout(400);
}

async function shot(tag) {
    if (shots) {
        fs.mkdirSync(shots, { recursive: true });
        await screen.screenshot({ path: path.join(shots, tag + '.png') });
    }
}

async function front(app) {
    assert.ok(await until(async () => await request(page, 'app') === app, 15000), app);
    await page.waitForTimeout(800);
}

async function windowTitle(title) {
    assert.ok(await until(async () => (await request(page, 'windows')).some(
        (w) => w.visible && w.title.trim() === title), 10000), title);
}

async function desk() {
    await page.waitForFunction(() => window.executor?.frames || window.executor?.stopped);
    assert.equal(await page.evaluate(() => executor.stopped), null);
    await front('Browser');
    await windowTitle('MacPhoenix');
    assert.deepEqual(await request(page, 'volumes'), ['MacPhoenix']);
}

try {
    await page.goto(server.url + '/?local=1&scale=2&size=640x480&system=' + encodeURIComponent(name));
    await desk();
    await shot('desk');
    await click(166, 205);
    await page.keyboard.type('hello phoenix', { delay: 60 });
    await click(143, 382); // Save
    assert.ok(await until(async () => !(await request(page, 'stats')).unsynced, 8000));
    await page.reload();
    await desk();
    await click(166, 205);
    assert.ok((await request(page, 'drawn')).some((line) => line.includes('hello phoenix')));
    await shot('note');
    await click(488, 383); // Back
    console.log('PASS Note Pad saved, reloaded and reopened');

    for (const [app, x, y] of [['NIH Image 1.62', 320, 205], ['GnuChessMac 4.0', 166, 301],
                                ['MacGnuGo', 320, 301], ['Files', 475, 205]]) {
        await click(x, y);
        await front(app);
        if (app === 'NIH Image 1.62') {
            await page.keyboard.press('Meta+KeyO', { delay: 80 });
            await page.waitForTimeout(1000);
            await page.keyboard.type('orbit', { delay: 100 });
            await page.keyboard.press('Enter', { delay: 100 });
            await windowTitle('Orbit.tif');
        } else if (app === 'MacGnuGo') {
            await page.keyboard.press('Meta+KeyN', { delay: 80 });
            await page.waitForTimeout(700);
            await click(375, 277);
            await windowTitle('New Game');
        } else if (app === 'GnuChessMac 4.0') {
            await windowTitle('Gnu Chess');
        }
        await shot(app);
        await page.keyboard.press('Meta+KeyQ', { delay: 85 });
        await front('Browser');
        console.log('PASS', app, 'opened and returned to desk');
    }
    assert.deepEqual(server.api, []);
} finally {
    await browser.close();
    server.stop();
}

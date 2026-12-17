// node executor/tests/web/tab_demo.mjs DIR IMAGE [SHOTS]
// Exercise the actual 68k desk with mouse and keyboard. No host launch requests.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { launch, newPage, request, until } from './harness.mjs';
import { startStatic } from './static.mjs';

const [dir, image, shots] = process.argv.slice(2);
const name = path.basename(image);
const record = JSON.parse(fs.readFileSync(image + '.json'));
const finder = record.system === '7.5.3';
const showcase = finder || record.title === 'MacPhoenix Showcase';
const launcher = finder ? 'Start Here' : 'Browser';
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
    if (finder) {
        await front('Finder');
        assert.match(await request(page, 'boot-info'), /^folder=\d+ 1875 /);
        // Exercise the real dialog on a reload, leaving the guest's policy intact.
        if ((await request(page, 'windows')).some((w) => w.title === "Please Don't Get this Often")) {
            console.log('7.5.3 improper-shutdown alert on reload');
            await click(475, 355);
            await windowTitle('Desktop');
        }
        await shot('finder');
        const b = await screen.boundingBox();
        await page.mouse.dblclick(b.x + b.width * 56 / 640, b.y + b.height * 76 / 480, { delay: 60 });
    }
    await front(launcher);
    await windowTitle('MacPhoenix');
    assert.deepEqual(await request(page, 'volumes'), ['MacPhoenix']);
}

try {
    await page.goto(server.url + '/?local=1&scale=2&size=640x480&system=' + encodeURIComponent(name));
    await desk();
    await shot('desk');
    await click(...(showcase ? [140, 382] : [166, 205]));
    await page.keyboard.type('hello phoenix', { delay: 60 });
    await click(143, 382); // Save
    assert.ok(await until(async () => !(await request(page, 'stats')).unsynced, 8000));
    await page.reload();
    await desk();
    await click(...(showcase ? [140, 382] : [166, 205]));
    assert.ok((await request(page, 'drawn')).some((line) => line.includes('hello phoenix')));
    await shot('note');
    await click(488, 383); // Back
    console.log('PASS Note Pad saved, reloaded and reopened');

    for (const [app, x, y] of [['NIH Image 1.62', 320, 205], ['GnuChessMac 4.0', 166, 301],
                                ['MacGnuGo', 320, 301], [finder ? 'SimpleText' : 'Files', 475, showcase ? 301 : 205]]) {
        if (showcase && app === 'GnuChessMac 4.0') {
            await click(490, 120);
            await shot('games');
        }
        if (showcase && (app === 'Files' || app === 'SimpleText'))
            await page.keyboard.press('Tab', { delay: 90 });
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
        await front(launcher);
        console.log('PASS', app, 'opened and returned to desk');
    }
    if (showcase) {
        // Each title gets a fresh start to keep its first-run dialogs separate.
        const titles = [
            // App name, shelf, zero-based tile, window expected at launch.
            ['BBEdit Lite 4.1', 'Apps', 0, 'untitled'],
            ['MathPad', 'Apps', 2, 'MathPad_'],
            ['SoundApp Fat', 'Apps', 3, 'Information'],
            ['Disinfectant', 'Apps', 4, 'Disinfectant'],
            ['Scarab of RA 1.4', 'Games', 0, 'Scarab of RA'],
            ['Bolo 0.99.7', 'Games', 1, 'Network Selection'],
            ['Continuum', 'Games', 2, 'TitlePage'],
            ['Moria', 'Games', 5, null],
        ];
        for (const [app, shelf, tile, title] of titles) {
            await page.reload();
            await desk();
            if (shelf === 'Games')
                await click(490, 120);
            await click(166 + 153 * (tile % 3), tile < 3 ? 205 : 301);
            await front(app);
            if (title)
                await windowTitle(title);
            if (app === 'BBEdit Lite 4.1') {
                await page.keyboard.type('hello from macphoenix', { delay: 60 });
                assert.ok((await request(page, 'drawn')).join('').includes('macphoenix'));
            } else if (app === 'SoundApp Fat') {
                await click(457, 353);
                await page.keyboard.press('Meta+KeyP', { delay: 100 });
                await page.waitForTimeout(800);
                const before = await page.evaluate(() => executor.audioFrames);
                await click(434, 284);
                await windowTitle('SoundApp Status');
                assert.ok(await until(() => page.evaluate((n) => executor.audioFrames > n + 20, before), 5000));
            } else if (app === 'Moria') {
                await page.keyboard.press('Meta+KeyN', { delay: 90 });
                await windowTitle('Moria');
            }
            await shot(app);
            if (finder && app === 'BBEdit Lite 4.1') {
                // Return from an app with an icon to the desk with no icon suite.
                await page.keyboard.press('Meta+KeyA', { delay: 90 });
                await page.keyboard.press('Backspace', { delay: 90 });
                await page.keyboard.press('Meta+KeyQ', { delay: 90 });
                await page.waitForTimeout(500);
                if (await request(page, 'app') === app)
                    await page.keyboard.press('Meta+KeyD', { delay: 90 });
                await front(launcher);
                await page.keyboard.press('Meta+KeyQ', { delay: 90 });
                await front('Finder');
            }
            console.log('PASS', app, 'showcase');
        }
    }
    assert.deepEqual(server.api, []);
} finally {
    await browser.close();
    server.stop();
}

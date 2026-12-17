// Direct HFS boot through the Go server, with a fresh store per test.
// node executor/tests/web/tab_direct.mjs DIR LIBRARY
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { open, request, until } from './harness.mjs';

const [dir, images] = process.argv.slice(2);
const systems = ['boot-7.6.1.img', 'boot-8.6.img'];
if (!images || systems.some((name) => !fs.existsSync(path.join(images, name)))) {
    console.log('SKIP: need the 7.6.1 and 8.6 library boot disks');
    process.exit(77);
}

function query(name) {
    return `disk=disks/${name}&system=${name}` + (name === systems[1] ? '&ppc=1' : '');
}

const { page, close, server } = await open(dir, {
    images, include: systems, log: false, query: 'direct=1&' + query(systems[0]),
});
const errors = [];
page.on('pageerror', (e) => errors.push(e.message));
const saved = () => page.evaluate(() => fetch('api/sync').then((r) => r.json()));
const marker = 'Macintosh HD:System Folder:Preferences:WASM direct test';

async function ready() {
    await page.waitForFunction(() => window.executor?.frames || window.executor?.stopped, null, { timeout: 60000 });
    assert.equal(await page.evaluate(() => executor.stopped), null);
    assert.ok(await until(async () => await request(page, 'app') === 'Finder', 30000));
}
async function idle() {
    assert.ok(await until(async () => (await request(page, 'stats')).unsynced === 0, 30000));
}

try {
    for (const [index, name] of systems.entries()) {
        if (index)
            await page.goto(`${server.url}/?direct=1&${query(name)}`);
        await ready();
        assert.deepEqual(await request(page, 'volumes'), ['Macintosh HD']);
        assert.match(await request(page, 'boot-info'), /^folder=\d+ /);
        assert.ok(!(await request(page, 'list', '/executor')).includes('System Folder'));
        assert.equal(await request(page, 'touch', marker), 0);
        await idle();
        const state = await saved();
        assert.deepEqual(state.volumes, []);
        assert.ok(state.overlays.some((o) => o.name === name && o.key.endsWith('.direct') && o.blocks));
        await page.reload();
        await ready();
        assert.equal(await request(page, 'verify-touch', marker), 0);
        await idle();
        console.log('PASS', name, 'Finder, boot folder and persistent HFS writes');
    }

    // A failed restore must stop, even if the underlying image is available.
    const overlays = /\/api\/sync\/overlays\/[^/]+\.direct\?since=/;
    await page.context().route(overlays, (route) => route.fulfill({ status: 503 }));
    await page.reload();
    await page.waitForFunction(() => window.executor?.stopped, null, { timeout: 30000 });
    assert.match(await page.evaluate(() => executor.stopped), /Could not restore/);
    assert.equal(await page.evaluate(() => executor.frames), 0);
    await page.context().unroute(overlays);
    await page.reload();
    await ready();
    assert.equal(await request(page, 'verify-touch', marker), 0);
    await idle();
    console.log('PASS failed overlay restore stops and retry recovers the save');

    // Switching back must not expose the experimental overlay or suppress sideload.
    await page.goto(`${server.url}/?${query(systems[1])}`);
    await ready();
    assert.ok((await request(page, 'volumes')).includes('executor'));
    assert.ok((await request(page, 'list', '/executor')).includes('System Folder'));
    assert.equal(await request(page, 'verify-touch', marker), -43);
    assert.deepEqual(errors, []);
    console.log('PASS legacy System volume and image remain isolated');
} finally {
    await close();
}

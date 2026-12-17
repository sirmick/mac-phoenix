// Bare static hosting. Two pages share an origin and OPFS, no Go process.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { launch, newPage, request, until, diskButton, diskState, openDisks, closeDisks } from './harness.mjs';
import { startStatic } from './static.mjs';

const [dir, images] = process.argv.slice(2);
const boot = 'boot-8.6.img';
if (!images || !fs.existsSync(path.join(images, boot))) {
    console.log('SKIP: no 8.6 boot disk');
    process.exit(77);
}
const server = await startStatic(dir, { images, include: [boot] });
const browser = await launch();
const page = await newPage(browser, { log: false });
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'executor-local-'));
const url = server.url + '/?local=1&ppc=1&disk=disks/' + boot + '&system=' + boot;
const marker = 'Macintosh HD:local-test';
const errors = [];
page.on('pageerror', (e) => errors.push(e.message));
page.on('dialog', (dialog) => dialog.accept());

async function ready() {
    await page.waitForFunction(() => window.executor?.frames || window.executor?.stopped, null, { timeout: 60000 });
    assert.equal(await page.evaluate(() => executor.stopped), null);
    assert.ok(await until(async () => await request(page, 'app') === 'Finder', 30000));
    assert.deepEqual(await request(page, 'volumes'), ['Macintosh HD']);
}
async function saved() {
    assert.ok(await until(async () => !(await request(page, 'stats')).unsynced, 15000));
}
try {
    await page.goto(url);
    await ready();
    assert.ok(server.ranges.some(([a, b]) => b > a));
    assert.equal(await request(page, 'touch', marker), 0);
    await saved();
    assert.ok(await until(async () => (await diskState(page, boot)).includes('in this browser'), 5000));
    await page.evaluate(() => Settings.set({ input: { right_click: 'click' } }));
    await page.reload();
    await ready();
    assert.equal(await request(page, 'verify-touch', marker), 0);
    assert.equal(await page.evaluate(() => Settings.where), 'browser');
    assert.equal(await page.evaluate(() => Settings.get('input.right_click')), 'click');
    console.log('PASS static byte ranges, local settings, disk writes across reload');

    // Exercise short writes, an uncommitted tail, and compaction on a
    // separate real OPFS file without damaging the machine under test.
    const result = await page.workers()[0].evaluate(async () => {
        const open = async () => {
            const o = Overlay.open('scratch.img', new File([new Uint8Array(2 << 20)], 'scratch.img'), 'scratch');
            await LocalDisks.open(o, 'a'.repeat(64));
            return o;
        };
        let o = await open();
        o.write(4095, Uint8Array.of(42, 43));
        LocalDisks.flush(o);
        const file = o.local.file;
        const committed = file.getSize();
        o.write(4095, Uint8Array.of(1, 2));
        o.local.file = {
            write: (bytes, options) => {
                if (bytes.length === 12)
                    throw new DOMException('simulated quota', 'QuotaExceededError');
                return file.write(bytes, options);
            },
            flush: () => file.flush(),
            truncate: (size) => file.truncate(size),
        };
        let failed;
        try { LocalDisks.flush(o); } catch (e) { failed = e.name; }
        const pending = o.pending.size;
        const rolledBack = file.getSize() === committed;
        o.local.file = file;
        LocalDisks.flush(o);
        file.truncate(file.getSize() - 3); // simulate interruption before the commit completed
        file.close();
        o = await open();
        const recovered = [...o.read(4095, 2)];
        for (let i = 1; i <= 5; i++) {
            o.write(0, new Uint8Array(2 << 20).fill(i));
            LocalDisks.flush(o);
        }
        const oldSize = o.local.file.getSize();
        o.local.file.close();
        o = await open();
        const smaller = o.local.file.getSize() < oldSize;
        const intact = o.read(0, 2 << 20).every((byte) => byte === 5);
        o.local.file.close();
        return { failed, pending, rolledBack, recovered, smaller, intact };
    });
    assert.deepEqual(result, { failed: 'QuotaExceededError', pending: 2, rolledBack: true,
                               recovered: [42, 43], smaller: true, intact: true });
    console.log('PASS quota error, torn commit, cross-block write and compaction');

    const other = await page.context().newPage();
    await other.goto(url);
    await other.waitForFunction(() => window.executor?.stopped, null, { timeout: 15000 });
    assert.match(await other.evaluate(() => executor.stopped), /another tab/);
    await other.close();
    console.log('PASS second writer refused');

    const downloaded = page.waitForEvent('download', { timeout: 60000 });
    await diskButton(page, boot, 'download');
    const backup = path.join(scratch, 'backup.img');
    await (await downloaded).saveAs(backup);
    assert.equal(fs.statSync(backup).size, server.library[0].size);
    await diskButton(page, boot, 'revert');
    await ready();
    assert.equal(await request(page, 'verify-touch', marker), -43);
    console.log('PASS exported merged disk, reverted original');

    await page.goto(server.url + '/?local=1');
    await page.locator('#disks-panel').waitFor({ state: 'visible' });
    await Promise.all([page.waitForEvent('load'), page.setInputFiles('#add', backup)]);
    await page.locator('#disks-panel').waitFor({ state: 'visible' });
    await openDisks(page);
    await page.waitForFunction(() => [...document.querySelectorAll('#system option')].some(o => o.value === 'backup.img'),
                               null, { timeout: 30000 });
    await page.evaluate(() => {
        const pick = document.getElementById('system');
        pick.value = 'backup.img';
        pick.dispatchEvent(new Event('change'));
    });
    await closeDisks(page);
    await ready();
    assert.equal(await request(page, 'verify-touch', marker), 0);
    await page.reload();
    await ready();
    assert.equal(await request(page, 'verify-touch', marker), 0);
    console.log('PASS restored exported image as a persistent local import');
    assert.deepEqual(errors, []);
    assert.deepEqual(server.api, []);
    console.log('PASS no backend requests');
} finally {
    await browser.close();
    server.stop();
    fs.rmSync(scratch, { recursive: true, force: true });
}

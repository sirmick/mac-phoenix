// W3's Finder check (docs/executor/DIRECTION.md): Apple's System and
// Finder from an uploaded disk image, in the tab.
//
//   node executor/tests/web/tab_finder.mjs DIR IMAGE [--aux-finder [--trash]]
//
// IMAGE: an HFS disk image with a blessed System Folder and a Finder (the
// tests use tests-7.5.5.img; it is only read: mounted read-only, its System
// Folder copied into the module's memory). Uploads it, chooses it as the
// System, waits for the Finder, then opens the image's disk icon with a
// double-click and checks its window came up; Executor ran it in 128 MB
// (the default on Apple's System: EV Nova's 53 MB partition, M1.md). Skips
// (77) without IMAGE.
import fs from 'node:fs';
import path from 'node:path';
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';

const [dir, image, mode, action] = process.argv.slice(2);
if (!image || !fs.existsSync(image)) {
    console.log(`SKIP: no System image (${image || 'none given'})`);
    process.exit(77);
}
const { page, close, server } = await open(dir, { log: false });
const lines = [];
page.on('worker', (w) => w.on('console', (m) => lines.push(m.text())));
let failed = 0;
const check = (ok, what) => {
    console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`);
    failed += !ok;
};

await firstFrame(page);
await page.setInputFiles('#add', image);
await firstFrame(page);
await pickSystem(page, path.basename(image));
await firstFrame(page, 60000);
const start = Date.now();
check(await until(() => request(page, 'app').then((a) => a === 'Finder'), 60000), 'the Finder is up');
console.log(`Finder after ${((Date.now() - start) / 1000).toFixed(1)} s`);
check(await until(() => request(page, 'windows').then((ws) => ws.some((w) => w.title === 'Desktop')), 15000),
      'its desktop window');
const command = lines.findLast((l) => / --applzone /.test(l)) || '';     // (the restart on it)
check(/ --applzone 124M /.test(command), `128 MB on Apple's System (${command.trim()})`);

// The image's volume: the Finder's disk icons are down the right edge,
// the startup disk ("executor", Executor's own volume) first; the image is
// the one named after its volume, found by trying the icon slots.
await page.waitForTimeout(3000);
const box = await page.locator('#screen').boundingBox();
const at = (x, y) => [box.x + x * box.width / 640, box.y + y * box.height / 480];
let opened = null;
for (const y of [155, 103, 207]) {
    await page.mouse.dblclick(...at(600, y));
    opened = await until(() => request(page, 'windows')
        .then((ws) => ws.find((w) => w.title && !['Desktop', 'executor', 'Host'].includes(w.title))), 8000);
    if (opened)
        break;
}
console.log('opened:', JSON.stringify(opened));
check(opened && opened.visible, "a double-click opens the image's disk window");
if (mode === '--aux-finder') {
    // The private 7.6.1 disk made by tools/aux311/finder.py. Exercise the
    // open window and leave no screenshot in the served directory.
    check(opened?.title === 'Macintosh HD', 'the fixture volume opened');
    await page.mouse.dblclick(...at(522, 110));
    const folder = await until(() => request(page, 'windows')
        .then((ws) => ws.find((w) => w.visible && w.title === 'System Folder')), 8000);
    check(folder, 'a second double-click opens System Folder');
    if (folder) {
        const [top, left] = folder.rect;
        await page.mouse.click(...at(left + 15, top + 9));
        check(await until(() => request(page, 'windows').then((ws) =>
            !ws.some((w) => w.visible && w.title === 'System Folder') &&
            ws.some((w) => w.visible && w.title === 'Macintosh HD')), 8000),
            'closing System Folder returns to the disk window');
    }

    // The disk window covers the writable startup disk. Work only in
    // the server's disposable /executor, never on the uploaded image.
    const key = (name) => page.keyboard.press(name, { delay: 85 });
    const visible = (title) => until(() => request(page, 'windows')
        .then((ws) => ws.find((w) => w.visible && w.title === title)), 8000);
    const file = (folder) => request(page, 'read', '/executor/' + folder + '/seed');
    const content = 'finder test';
    const saved = () => {
        const dir = path.join(server.data, 'volumes');
        const name = fs.existsSync(dir) && fs.readdirSync(dir)
            .find((n) => n.startsWith(path.basename(image) + '-') && n.endsWith('.json'));
        return name && JSON.parse(fs.readFileSync(path.join(dir, name))).manifest.files;
    };
    await key('Meta+w');
    await page.waitForTimeout(800);
    await page.mouse.dblclick(...at(600, 52));
    check(await visible('executor'), 'writable startup disk opens');
    await page.waitForTimeout(750);
    await key('Meta+n');
    await page.waitForTimeout(800);
    await page.keyboard.type('replay', { delay: 90 });
    await key('Enter');
    const created = await until(() => request(page, 'list', '/executor/replay'), 5000);
    check(created, 'Finder created replay');
    if (created) {
        await request(page, 'write', ['/executor/replay/seed', content]);
        let source = 'replay';
        for (const name of ['box', 'again']) {
            await key('Meta+d');
            const copy = source + ' copy';
            check(await until(async () => await file(copy) === content, 6000),
                  'Finder duplicated the seed into ' + copy);
            await page.waitForTimeout(500);
            await page.keyboard.type(name, { delay: 90 });
            await key('Enter');
            check(await until(async () => await file(name) === content && await file(copy) === null, 5000),
                  'renamed the duplicate to ' + name);
            source = name;
        }
        await key('Meta+i');
        check(await visible('again Info'), 'Get Info on the last duplicate');
        await key('Meta+w');
        check(await until(() => saved()?.['/executor/again/seed'], 20000), 'server saved the duplicate');
        // AppleDouble from the verified 7.0.1 (A/UX) fixture, including FNDR/MACS.
        check(saved()?.['/executor/System Folder/%Finder']?.sha ===
              'eb12facc77091c554b310cc3c1706dad62c1b6b7ea9c8b12abd2f6f0ed6980a6',
              'saved Finder matches the Q800 fixture');
        await page.reload();
        await firstFrame(page, 60000);
        check(await until(async () => await request(page, 'app') === 'Finder', 60000), 'Finder restarted');
        for (const name of ['replay', 'box', 'again'])
            check(await file(name) === content, name + ' retained the seed across reload');
        await page.waitForTimeout(3000);
        await page.mouse.move(...at(23, 9));
        await page.mouse.down();
        await page.waitForTimeout(350);
        await page.mouse.move(...at(70, 79));
        await page.waitForTimeout(350);
        await page.mouse.up();
        check(await visible('Calculator') && await request(page, 'app') === 'Calculator',
              'Apple menu opened Calculator');
        await key('Meta+q');
        check(await until(async () => await request(page, 'app') === 'Finder', 8000),
              'Calculator quit back to Finder');

        if (action === '--trash') {
            await page.waitForTimeout(600);
            await page.mouse.dblclick(...at(600, 52));
            check(await visible('executor'), 'reopened startup disk');
            await page.waitForTimeout(800);
            // The duplicate icons overlap. Use the exposed part of box.
            // Filesystem requests still work after a guest abort, so give
            // Finder fresh input after each drop and check its window.
            const drag = async (from, to) => {
                await page.mouse.move(...at(...from));
                await page.mouse.down();
                await page.waitForTimeout(180);
                await page.mouse.move(...at(...to), { steps: 16 });
                await page.waitForTimeout(250);
                await page.mouse.up();
            };
            const boxIcon = [190, 109];
            const trash = [592, 438];
            await drag([201, 127], boxIcon);
            check(await until(async () => await file('box/again') === content &&
                await file('again') === null, 6000), 'moved again into box');
            await page.mouse.dblclick(...at(...boxIcon));
            check(await visible('box'), 'Finder opened box after the drop');
            await key('Meta+w');
            await page.waitForTimeout(800);
            await drag(boxIcon, trash);
            check(await until(async () => await file('Trash/box/again') === content &&
                await file('Trash/box') === content && await file('box') === null, 6000),
                'moved box and both seeds to Trash');
            check(await file('replay') === content, 'original seed intact');
            await page.mouse.dblclick(...at(...trash));
            check(await visible('Trash'), 'Finder opened Trash after the drop');
        }
    }
} else {
    await page.locator('#screen').screenshot({ path: path.join(dir, 'tab_finder.png') });
}
await close();
console.log(failed ? `${failed} check(s) failed` : 'all passed');
process.exit(failed ? 1 : 0);

// Run the private HFS Terminal build from Finder. All commands go through
// the emulated keyboard. The drawn strings come from guest QuickDraw.
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';
import path from 'node:path';
import fs from 'node:fs';
import assert from 'node:assert/strict';

const [dir, system, disk, png] = process.argv.slice(2);
if (!fs.existsSync(system) || !fs.existsSync(disk)) process.exit(77);
const { page, close } = await open(dir, {log:false});
const screen = page.locator('#screen');
const ask = (op, arg) => request(page, op, arg);
const app = name => until(() => ask('app').then(a => a === name), 15000);
const expect = async text => {
    const ok = await until(() => ask('drawn').then(lines => lines.includes(text)), 6000);
    if (!ok) console.log((await ask('drawn')).slice(-26));
    assert(ok, 'missing guest text: ' + text);
    console.log('PASS', text);
};
const command = async text => {
    for (const key of text) {
        if (key === '|') await page.keyboard.press('Shift+Backslash');
        else if (key === '+') await page.keyboard.press('Shift+Equal');
        else if (key === ':') await page.keyboard.press('Shift+Semicolon');
        else if (key === '>') await page.keyboard.press('Shift+Period');
        else await page.keyboard.type(key);
        await page.waitForTimeout(50);
    }
    await page.keyboard.press('Enter');
};
try {
    await firstFrame(page);
    await page.setInputFiles('#add', system);
    await firstFrame(page);
    await pickSystem(page, path.basename(system));
    await firstFrame(page, 60000);
    assert(await app('Finder'));
    await page.setInputFiles('#add', disk);
    assert(await until(() => ask('volumes').then(names => names.includes('UNIX')), 15000));
    assert.equal(await ask('launch','UNIX:Terminal'),0);
    assert(await app('Terminal'));
    await screen.click({position:{x:100,y:100}});
    await command('uname -a');
    await expect('A/UX executor 3.1.1 SVR2 mc68040');
    // The optional Commando image advertises its extra guest resources.
    if ((await ask('drawn')).some(s => s.startsWith('Try cmdo ls'))) {
        await command('echo shared >/tmp/mick');
        await command('cmdo ls');
        assert(await app('cmdo'));
        await expect('ls Options');
        await page.waitForTimeout(400);
        const frame = await screen.boundingBox();
        const at = (x, y) => [frame.x + x * frame.width / 640, frame.y + y * frame.height / 480];
        await page.mouse.click(...at(495, 254), { delay: 100 });
        await expect('Continue');
        await page.mouse.move(...at(150, 145));
        await page.mouse.down();
        await page.waitForTimeout(300);
        await page.mouse.move(...at(150, 161));
        await page.waitForTimeout(150);
        await page.mouse.up();
        await expect('Redirect to:');
        await page.keyboard.type('result', { delay: 100 });
        await page.keyboard.press('Enter');
        await expect('ls >/result');
        await page.mouse.click(...at(503, 263), { delay: 100 });
        await page.waitForTimeout(350);
        await page.keyboard.press('Enter');
        assert(await app('Terminal'));
        await page.waitForTimeout(450);
        await command('cat /result');
        await expect('shlib'); // a directory entry printed by cat
        await command('cmdo wc');
        assert(await app('cmdo'));
        await expect('wc Options');
        await page.waitForTimeout(300);
        await page.keyboard.press('Meta+Period');
        assert(await app('Terminal'));
        // Cancellation must leave both Terminal and its UNIX files alive.
        await command('echo cancel-ok');
        await expect('cancel-ok');
        await command('cmdo grep');
        assert(await app('cmdo'));
        await expect('grep Options');
        await page.keyboard.type('har', { delay: 100 });
        await page.mouse.click(...at(185, 182), { delay: 100 });
        await expect('Selected files');
        await page.keyboard.type('tmp', { delay: 80 });
        await page.mouse.click(...at(437, 322), { delay: 100 });
        await page.mouse.click(...at(437, 322), { delay: 100 });
        await page.mouse.click(...at(437, 219), { delay: 100 });
        await expect('grep har /tmp/mick');
        await page.keyboard.press('Enter');
        assert(await app('Terminal'));
        await page.waitForTimeout(700);
        await expect('shared');
    }
    await command('echo hello | cat');
    await expect('hello');
    await command('expr 6 + 7');
    await expect('13');
    await page.keyboard.type('echo edix', {delay:50});
    await page.keyboard.press('Backspace');
    await command('t');
    await expect('edit');
    await page.keyboard.press('ArrowUp');
    await page.keyboard.press('Backspace');
    await command('ted');
    await expect('edited');
    await command('echo kept >/tmp/test');
    await command('cat /tmp/test');
    await expect('kept');
    await screen.screenshot({path:png});
    await command('ls /bin');
    await expect('uname');
    // The arrow at the top of the scroll bar should bring earlier rows back.
    const box = await screen.boundingBox();
    await page.mouse.click(box.x + box.width * 532/640, box.y + box.height * 68/480);
    await command('echo recalled');
    await expect('recalled');
    await command('exit 7');
    await expect('Shell exited (7). Command-N restarts the shell.');
    await page.keyboard.press('Meta+n');
    await expect('Restarting /bin/sh');
    await command('echo restart');
    await expect('restart');
    await command('while :; do :; done');
    await page.keyboard.press('Control+c');
    await command('echo recovered');
    await expect('recovered');
    await command('cat /tmp/test | sed s/k/w/');
    await expect('wept');
    await page.keyboard.press('Meta+q');
    assert(await app('Finder'));
    assert.equal(await ask('launch','UNIX:Terminal'),0);
    assert(await app('Terminal'));
    await command('echo again');
    await expect('again');
} catch (e) {
    await screen.screenshot({path:png+'.failure.png',timeout:3000});
    throw e;
} finally {
    await close();
}

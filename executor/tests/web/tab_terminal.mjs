// Run the private HFS Terminal build from Finder. All commands go through
// the emulated keyboard. The drawn strings come from guest QuickDraw.
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';
import path from 'node:path';
import fs from 'node:fs';
import assert from 'node:assert/strict';

const [dir, system, disk, png, mode] = process.argv.slice(2);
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
        else if (key === '$') await page.keyboard.press('Shift+4');
        else if (key === '+') await page.keyboard.press('Shift+Equal');
        else if (key === ':') await page.keyboard.press('Shift+Semicolon');
        else if (key === '>') await page.keyboard.press('Shift+Period');
        else await page.keyboard.type(key);
        await page.waitForTimeout(50);
    }
    await page.keyboard.press('Enter');
};

async function editAndRecall() {
    await page.keyboard.type('echo edix', {delay:50});
    await page.keyboard.press('Backspace');
    await command('t');
    await expect('edit');
    await page.keyboard.press('ArrowUp');
    await page.keyboard.press('Backspace');
    await command('ted');
    await expect('edited');
}

async function nestedShell() {
    // Drawn retains earlier frames. Require a prompt after this command's
    // completed echo, before typing anything else into the shell.
    async function prompted(text) {
        await command(text);
        let lines;
        const result = await until(async () => {
            lines = await ask('drawn');
            const echo = lines.lastIndexOf('# ' + text);
            const prompt = lines.lastIndexOf('# ');
            if (echo >= 0 && prompt > echo) return lines.slice(echo + 1, prompt);
        }, 6000);
        assert(result, 'no fresh prompt after ' + text + ': ' + JSON.stringify(lines.slice(-16)));
        return result;
    }

    async function pid(label) {
        const [line] = await prompted('echo ' + label + ' $$');
        assert.match(line, new RegExp('^' + label + ' [0-9]+$'));
        return line.split(' ')[1];
    }

    const parent = await pid('parent');
    assert((await prompted('ls')).length);
    assert.deepEqual(await prompted('sh'), []);
    assert.notEqual(await pid('child'), parent);
    assert.deepEqual(await prompted('expr 419 + 73'), ['492']);
    assert.deepEqual(await prompted('exit'), []);
    assert.equal(await pid('resumed'), parent);
    assert.deepEqual(await prompted('echo expr 27 + 5 | sh'), ['32']);
    console.log('PASS nested sh prompts, return to parent, noninteractive piped sh');
}

// --aux-finder uses the fresh 7.0.1 (A/UX) fixture from tools/aux311/finder.py.
// The fourth desktop icon follows executor, Host and Macintosh HD.
async function finderSession() {
    const visible = title => ask('windows').then(ws => ws.some(w => w.visible && w.title === title));
    assert(await until(() => visible('Desktop'), 15000), 'Finder desktop');
    await expect('UNIX');
    const box = await screen.boundingBox();
    await page.mouse.dblclick(box.x + box.width * 600/640, box.y + box.height * 207/480);
    assert(await until(() => visible('UNIX'), 8000), 'Finder opened UNIX');
    await expect('Terminal');
    await page.keyboard.press('t', {delay:85});
    await page.keyboard.press('Meta+o', {delay:85});
    assert(await app('Terminal'), 'Terminal foreground');
    assert(await until(() => visible('A/UX Terminal'), 8000), 'Terminal window');
    await expect('# ');
    console.log('PASS Finder opened Terminal at the shell prompt');

    await nestedShell();

    // Match complete QuickDraw lines so the echoed input cannot satisfy the checks.
    await command('uname -a');
    await expect('A/UX executor 3.1.1 SVR2 mc68040');
    await command('cd /tmp');
    await command('pwd');
    await expect('/tmp');
    await command('echo amber >sample');
    await command('cat /tmp/sample');
    await expect('amber');
    await command('cat sample | sed s/am/tim/');
    await expect('timber');
    await editAndRecall();
    await command('expr 6 + 7');
    await expect('13');
    assert(await visible('A/UX Terminal'));
    await screen.screenshot({path:png});
    await page.keyboard.press('Meta+q');
    assert(await app('Finder'), 'Finder foreground after quit');
    assert(await until(() => visible('UNIX'), 8000), 'UNIX still open');
    await page.keyboard.press('Meta+w', {delay:85});
    assert(await until(() => ask('windows').then(ws =>
        !ws.some(w => w.visible && w.title === 'UNIX') &&
        ws.some(w => w.visible && w.title === 'Desktop')), 8000), 'Finder closed UNIX');
    console.log('PASS shell commands and quit to responsive Finder');
}

async function run() {
    await firstFrame(page);
    await page.setInputFiles('#add', system);
    await firstFrame(page);
    await pickSystem(page, path.basename(system));
    await firstFrame(page, 60000);
    assert(await app('Finder'));
    await page.setInputFiles('#add', disk);
    assert(await until(() => ask('volumes').then(names => names.includes('UNIX')), 15000));
    if (mode === '--aux-finder') return finderSession();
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
    await editAndRecall();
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
}

try {
    await run();
} catch (e) {
    await screen.screenshot({path:png+'.failure.png',timeout:3000});
    throw e;
} finally {
    await close();
}

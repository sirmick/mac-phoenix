// Private Q800 disk. The browser reads a File directly, outside the web root.
import path from 'node:path';
import assert from 'node:assert/strict';
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';

const [dir, image, disk] = process.argv.slice(2);
const { page, close } = await open(dir, { log: false });
try {
    await firstFrame(page);
    await page.setInputFiles('#add', image);
    await firstFrame(page);
    await pickSystem(page, path.basename(image));
    await firstFrame(page, 60000);
    for (const reload of [false, true]) {
        if (reload) {
            await page.reload();
            await firstFrame(page, 60000);
        }
        assert(await until(async () => (await request(page, 'app')) === 'Finder', 30000));
        await page.evaluate(() => {
            const el = document.createElement('input');
            el.type = 'file';
            el.id = 'ufs';
            document.body.appendChild(el);
        });
        await page.setInputFiles('#ufs', disk);
        const mounted = await page.evaluate(() =>
            executor.request('aux-mount', document.querySelector('#ufs').files[0]));
        assert.equal(mounted, true, mounted.error);
        const cmd = reload ? 'cat /tmp/ufs-test' : 'echo hello >/tmp/ufs-test';
        let r = await request(page, 'aux-shell', cmd);
        let output = r.output;
        for (let i = 0; i < 100 && r.status === -1; ++i) {
            r = await request(page, 'aux-poll');
            output += r.output;
        }
        assert.equal(r.status, 0, r.error);
        if (reload) assert.equal(output, 'hello\n');
        assert.equal(await request(page, 'aux-sync'), true);
        if (reload) {
            let shell = await request(page, 'aux-exec', '/mac/bin/CommandShell');
            assert.equal(shell.status, -1, shell.error);
            assert(await until(async () => {
                shell = await request(page, 'aux-poll');
                if (shell.error) throw Error(shell.error);
                return (await request(page, 'drawn')).includes('# ');
            }, 20000, 100));
            await page.locator('#screen').focus();
            const poll = async () => {
                const r = await request(page, 'aux-poll');
                assert.equal(r.status, -1, r.error);
            };
            const type = async (text, expected) => {
                const keys = {
                    '!': 'Shift+Digit1', ' ': 'Space', '$': 'Shift+Digit4', '|': 'Shift+Backslash', '>': 'Shift+Period',
                    '(': 'Shift+Digit9', ')': 'Shift+Digit0', '{': 'Shift+BracketLeft',
                    '}': 'Shift+BracketRight', '"': 'Shift+Quote', '?': 'Shift+Slash',
                    ':': 'Shift+Semicolon', '&': 'Shift+Digit7', '#': 'Shift+Digit3', '<': 'Shift+Comma',
                };
                for (const ch of text)
                    await page.keyboard.press(keys[ch] ?? ch, { delay: 65 });
                await page.keyboard.press('Enter');
                if (expected) assert(await until(async () => {
                    await poll();
                    return (await request(page, 'drawn')).includes(expected);
                }, 5000, 50), JSON.stringify((await request(page, 'drawn')).slice(-10)));
            };
            await type('cd /tmp', '# cd /tmp');
            await type('marker=kept', '# marker=kept');
            await type('echo before $$ $marker', 'before 2 kept');
            await type('pwd', '/tmp');
            await type('while :; do :; done &');
            await type('b=$!');
            await type('cat | cat', '# cat | cat');
            await type('line', 'line');
            await page.keyboard.press('Control+c', { delay: 80 });
            await type('echo after $$ $marker `pwd`', 'after 2 kept /tmp');
            await type('echo again | cat', 'again');
            await type('kill -0 $b; echo live=$?', 'live=0');
            await type('exit', '# exit');
            // The Mac app stays alive. Exercise its actual New command.
            for (let i = 0; i < 12; ++i) await poll();
            assert.equal(await request(page, 'app'), 'CommandShell');
            await page.keyboard.press('Meta+n', { delay: 100 });
            for (let i = 0; i < 24; ++i) await poll();
            await type('echo reopened', 'reopened');
            await type('kill -0 3', 'kill: 3: no such process');
            await type('cd /tmp');
            await type("echo 'int main() { return 42; }' > hello.c");
            await type('cc hello.c -o hello && ./hello; echo cc=$?', 'cc=42');
            for (const word of ['first', 'second']) {
                await type("echo '#include <stdio.h>' > hello.c");
                await type(`echo 'int main(){puts("${word}");return 0;}' >> hello.c`);
                await type('cc hello.c -o hello && ./hello', word);
            }
            await type("echo 'int main(){return value();}' > main.c");
            await type("echo 'int value(){return 42;}' > value.c");
            await type("echo 'sum: main.o value.o; cc main.o value.o -o sum' > makefile");
            await type('make && ./sum; echo sum=$?', 'sum=42');
            await type('make', "Make: `sum' is up to date.");
            // A/UX stat reports whole seconds. Cross a tick before the edit.
            await page.waitForTimeout(1100);
            await type("echo 'int value(){return 43;}' > value.c");
            const rebuild = 'make && ./sum; echo edited=$?';
            await type(rebuild, 'edited=43');
            const lines = await request(page, 'drawn');
            const last = lines.lastIndexOf('# ' + rebuild);
            assert(last >= 0, JSON.stringify(lines.slice(-12)));
            const compiled = lines.slice(last).map(s => s.trim()).filter(s => s.startsWith('cc '));
            assert.deepEqual(compiled, ['cc -O -c value.c', 'cc main.o value.o -o sum']);
            await type('echo alpha > note');
            await type('vi note', '~');
            await page.keyboard.press('Shift+KeyA');
            await page.keyboard.type(' beta', { delay: 65 });
            await page.keyboard.press('Escape');
            await type(':wq');
            await type('echo saved=`cat note`', 'saved=alpha beta');

            await type('while :; do :; done &');
            await type('b=$!');
            for (const key of ['Meta+Period', 'Enter']) {
                await page.keyboard.press('Meta+w', { delay: 100 });
                assert(await until(async () => {
                    await poll();
                    return (await request(page, 'drawn')).slice(-5).includes('running?');
                }, 5000, 50));
                await page.keyboard.press(key, { delay: 80 });
                for (let i = 0; i < 24; ++i) await poll();
                if (key === 'Meta+Period')
                    await type('kill -0 $b; echo still=$?', 'still=0');
            }
            await page.keyboard.press('Meta+n', { delay: 100 });
            for (let i = 0; i < 32; ++i) await poll();
            await type('echo fresh', 'fresh');
            assert.equal(await request(page, 'app'), 'CommandShell');
        }
        assert.equal(await request(page, 'aux-reset'), true);
    }
} finally {
    await close();
}

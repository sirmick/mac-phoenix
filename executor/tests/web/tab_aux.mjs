// Integration against a local extraction of the A/UX 3.1.1 disk.
import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';

const [dir, image, root] = process.argv.slice(2);
if (!fs.existsSync(image) || !fs.existsSync(path.join(root, 'bin/sh'))) process.exit(77);
const { page, close } = await open(dir, { log: false });
try {
    await firstFrame(page);
    await page.setInputFiles('#add', image);
    await firstFrame(page);
    await pickSystem(page, path.basename(image));
    await firstFrame(page, 60000);
    assert(await until(() => request(page, 'app').then(a => a === 'Finder'), 30000));
    const files = ['bin/sh', 'bin/cat', 'bin/expr', 'bin/grep', 'bin/ls', 'shlib/libc1_s'];
    const hybrid = fs.existsSync(path.join(root, 'mac/bin/cmdo'));
    if (hybrid) files.push('mac/bin/cmdo', 'mac/bin/%cmdo', 'mac/bin/CommandShell',
        'mac/bin/%CommandShell', 'mac/bin/Commando', 'mac/lib/cmdo/l/ls', 'shlib/libmac1_s');
    const grep = hybrid && fs.existsSync(path.join(root, 'mac/lib/cmdo/g/grep'));
    if (grep) files.push('mac/lib/cmdo/g/grep');
    const probe = fs.existsSync(path.join(root, 'bin/probe'));
    if (probe) files.push('bin/probe');
    for (const file of files) {
        const bytes = fs.readFileSync(path.join(root, file));
        await page.evaluate(s => executor.request('write',
            ['/tmp/prog', Uint8Array.from(atob(s), c => c.charCodeAt(0))]), bytes.toString('base64'));
        assert.equal(await request(page, 'aux-load', '/' + file + ' /tmp/prog'), true);
    }
    if (hybrid) {
        const screen = page.locator('#screen');
        const drawn = text => until(() => request(page, 'drawn').then(lines => lines.includes(text)), 4000, 50);
        async function startDialog(name) {
            let r = await request(page, 'aux-exec', '/mac/bin/cmdo\n' + name);
            for (let i = 0; r.status === -1 && i < 32; ++i) {
                if (await request(page, 'app') === 'cmdo') break;
                r = await request(page, 'aux-poll');
            }
            assert.equal(r.status, -1, r.error);
            assert.equal(await request(page, 'app'), 'cmdo');
            assert.equal((await request(page, 'aux-poll')).status, -1);
            await screen.focus();
            assert(await drawn(name + ' Options'));
        }

        const box = await screen.boundingBox();
        const point = (x, y) => [box.x + box.width * x / 640, box.y + box.height * y / 480];
        const click = (x, y) => page.mouse.click(...point(x, y), { delay: 100 });
        async function dialog(key, option = '') {
            await startDialog('ls');
            if (option) {
                if (option === '-a') await click(107, 221); // List all files
                else await click(335, 170); // Long format
                assert(await drawn('ls ' + option), 'missing command preview');
            }
            if (process.env.SHOTS && key !== 'Cancel') {
                const shot = option === '-a' ? 'cmdo-all' : option ? 'cmdo-long' : 'cmdo';
                await screen.screenshot({ path: path.join(process.env.SHOTS, shot + '.png') });
            }
            if (key === 'Cancel') {
                // Leaving the button before release must not accept it.
                await page.mouse.move(...point(490, 327));
                await page.mouse.down();
                await page.waitForTimeout(100);
                await page.mouse.move(...point(400, 327));
                await page.mouse.up();
                await page.waitForTimeout(200);
                assert.equal((await request(page, 'aux-poll')).status, -1);
                await click(490, 327);
            } else if (key === 'Run') await click(484, 354);
            else await page.keyboard.press(key);
            const r = await finish(key);
            const output = r.output;
            if (key === 'Run') {
                assert.equal(r.status, 0, r.error);
                assert.match(output, /^ls -l\ntotal /);
                assert.match(output, /^d.*root +root .* bin$/m);
            } else if (key === 'Enter') {
                assert.equal(r.status, 0, r.error);
                if (option) assert.equal(output, 'ls -a\n.\n..\nbin\ndev\nmac\nshlib\ntmp\n');
                else assert.equal(output, 'ls\nbin\ndev\nmac\nshlib\ntmp\n');
            } else {
                assert.equal(r.status, 1, r.error);
                assert.equal(output, '');
            }
        }

        async function finish(key) {
            let r, output = '';
            assert(await until(async () => {
                r = await request(page, 'aux-poll');
                output += r.output;
                return r.status !== -1;
            }, 8000, 50), 'still waiting after ' + key);
            console.log(key, r.status, JSON.stringify(output), r.error);
            assert.equal(await request(page, 'app'), 'Finder');
            return { ...r, output };
        }

        await dialog('Enter');
        let shell = await request(page, 'aux-exec', '/mac/bin/CommandShell');
        assert.equal(shell.status, -1, shell.error);
        assert(await until(async () => {
            shell = await request(page, 'aux-poll');
            assert.equal(shell.status, -1, shell.error);
            return (await request(page, 'drawn')).includes('# ');
        }, 15000, 50), 'no guest shell prompt');
        assert.equal(await request(page, 'app'), 'CommandShell');
        await screen.focus();
        async function typeCommand(text, expected) {
            for (const ch of text)
                await page.keyboard.press(ch === ' ' ? 'Space' : ch === '>' ? 'Shift+Period' : ch, { delay: 65 });
            await page.keyboard.press('Enter');
            assert(await drawn(expected), 'missing PTY output from ' + text + ' ' + JSON.stringify((await request(page, 'drawn')).slice(-6)));
        }
        await typeCommand('echo hello >/tmp/lines', '# echo hello >/tmp/lines');
        await typeCommand('cat /tmp/lines', 'hello');
        await typeCommand('ls /tmp', 'lines');
        if (process.env.SHOTS)
            await screen.screenshot({ path: path.join(process.env.SHOTS, 'commandshell.png') });
        assert.equal(await request(page, 'aux-stop'), true);
        assert.equal(await request(page, 'app'), 'Finder');
        // The CommandShell child and subsequent jobs share the session tree.
        const saved = await request(page, 'aux-shell', 'cat /tmp/lines');
        assert.equal(saved.status, 0, saved.error);
        assert.equal(saved.output, 'hello\n');
        const command = await page.evaluate(() =>
            ['Meta', 'Control', 'Alt'].find(key => macKeycodeForEvent({ code: key + 'Left' }) === 0x37));
        assert(command);
        await dialog(command + '+Period');
        await dialog('Enter', '-a');
        await dialog('Cancel');
        // A held control must leave the request loop available. A synchronous
        // TrackControl here would wait forever for the mouse-up below.
        await startDialog('ls');
        await page.mouse.move(...point(490, 327));
        await page.mouse.down();
        let timeout;
        try {
            await page.waitForTimeout(150);
            const deadline = new Promise((_, reject) => {
                timeout = setTimeout(() => reject(new Error('Stop blocked by held mouse')), 3000);
            });
            assert.equal(await Promise.race([request(page, 'aux-stop'), deadline]), true);
            assert.equal(await request(page, 'app'), 'Finder');
        } finally {
            clearTimeout(timeout);
            await page.mouse.up();
        }
        if (grep) {
            for (const pattern of ['et', 'zz']) {
                await startDialog('grep');
                await request(page, 'aux-input', 'alpha\nbeta\n');
                await request(page, 'aux-eof');
                await page.keyboard.type(pattern + 'x', { delay: 80 });
                assert(await drawn('grep ' + pattern + 'x'), 'missing typed pattern');
                await page.keyboard.press('Backspace');
                assert(await drawn('grep ' + pattern), 'missing edited pattern');
                if (process.env.SHOTS && pattern === 'et')
                    await screen.screenshot({ path: path.join(process.env.SHOTS, 'cmdo-grep.png') });
                await page.keyboard.press('Enter');
                const match = pattern === 'et';
                assert.deepEqual(await finish('grep ' + pattern), {
                    status: match ? 0 : 1, output: 'grep ' + pattern + '\n' + (match ? 'beta\n' : ''), error: ''
                });
            }
            // Make files through the original UNIX shell. The picker only
            // sees the guest tree. No stdin is supplied to these grep jobs.
            const setup = "echo alpha >/tmp/lines; echo beta >>/tmp/lines; echo zeta >'/tmp/two words'";
            assert.equal((await request(page, 'aux-shell', setup)).status, 0);
            for (const multi of [false, true]) {
                await startDialog('grep');
                await request(page, 'aux-eof');
                await page.keyboard.type('et', { delay: 90 });
                await click(185, 182); // Files to search
                assert(await drawn('Selected files'));
                if (!multi) {
                    await click(438, 243); // Cancel the chooser only
                    await page.waitForTimeout(200);
                    assert.equal(await request(page, 'app'), 'cmdo');
                    await click(185, 182);
                }
                await page.keyboard.type('tmp', { delay: 80 });
                await click(438, 322); // Open
                assert(await drawn('/tmp/'));
                await click(438, 322); // Add lines
                assert(await drawn('/tmp/lines'));
                if (multi) {
                    await click(437, 347); // Remove the first choice, then restore it
                    await click(438, 322);
                    await click(192, 136);
                    await click(438, 322);
                    assert(await drawn('/tmp/two words'));
                }
                if (process.env.SHOTS)
                    await screen.screenshot({ path: path.join(process.env.SHOTS, 'cmdo-files.png') });
                await click(438, 219); // Done
                await page.waitForTimeout(400);
                if (process.env.SHOTS)
                    await screen.screenshot({ path: path.join(process.env.SHOTS, 'cmdo-selected.png') });
                if (!multi) {
                    await click(185, 182); // Cancel must preserve the accepted list
                    await page.waitForTimeout(200);
                    await click(438, 243);
                    await page.waitForTimeout(200);
                }
                await page.keyboard.press('Enter');
                const result = await finish('grep files');
                assert.equal(result.status, 0, result.error);
                if (multi) assert.equal(result.output,
                    "grep et /tmp/lines '/tmp/two words'\n/tmp/lines:beta\n/tmp/two words:zeta\n");
                else assert.equal(result.output, 'grep et /tmp/lines\nbeta\n');
            }
        }
        // Apple's ls -l resolves uid and gid through these guest files.
        for (const [file, data] of [['passwd', 'root:*:0:0:root:/:/bin/sh\n'], ['group', 'root:*:0:root\n']]) {
            await page.evaluate(s => executor.request('write', ['/tmp/prog', new TextEncoder().encode(s)]), data);
            assert.equal(await request(page, 'aux-load', '/etc/' + file + ' /tmp/prog'), true);
        }
        await dialog('Run', '-l');
        // Commando's CDEF 257 tracks a drag. Exercise real mouse events,
        // including dismissal outside the menu and a cancelled filename.
        async function drag(x, y, releaseX, releaseY) {
            await page.mouse.move(...point(x, y));
            await page.mouse.down();
            await page.waitForTimeout(200);
            await page.mouse.move(...point(releaseX, releaseY));
            await page.waitForTimeout(100);
            await page.mouse.up();
            await page.waitForTimeout(200);
        }
        async function redirect() {
            await startDialog('ls');
            await page.waitForTimeout(250);
            await click(495, 254);
            await page.waitForTimeout(350);
            assert(await drawn('Continue'));
        }
        async function newFile(x, y, name) {
            await drag(x, y, x, y + 16);
            assert(await drawn('Redirect to:'));
            await page.keyboard.type(name, { delay: 80 });
            await page.keyboard.press('Enter');
            assert(await drawn('/' + name));
        }
        async function runRedirect(preview) {
            assert(await drawn(preview), preview);
            await click(503, 263);
            await page.waitForTimeout(300);
            await page.keyboard.press('Enter');
            assert.deepEqual(await finish('redirect'), { status: 0, output: preview + '\n', error: '' });
        }
        async function contents(file, expected) {
            assert.deepEqual(await request(page, 'aux-shell', 'cat ' + file),
                             { status: 0, output: expected, error: '' });
        }

        await redirect();
        await drag(150, 145, 40, 280);
        await drag(150, 145, 150, 161);
        assert(await drawn('Redirect to:'));
        await page.keyboard.press('Escape');
        await page.waitForTimeout(300);
        await newFile(150, 145, 'h4out');
        await newFile(370, 145, 'h4err');
        await runRedirect('ls >/h4out 2>/h4err');
        const listing = 'bin\ndev\netc\nh4err\nh4out\nmac\nshlib\ntmp\n';
        await contents('/h4out', listing);
        await contents('/h4err', '');

        // Existing File, append, and Same as Stdout. Use a subdirectory.
        assert.equal((await request(page, 'aux-shell', 'echo seed >/tmp/example')).status, 0);
        await redirect();
        await drag(150, 145, 150, 177);
        assert(await drawn('Open'));
        await page.keyboard.type('tmp', { delay: 80 });
        await page.keyboard.press('Enter');
        assert(await drawn('/tmp/'));
        await page.keyboard.type('example', { delay: 80 });
        await page.keyboard.press('Enter');
        assert(await drawn('/tmp/example'));
        await click(191, 128);
        await drag(370, 145, 370, 193);
        // Commando includes a trailing space after the fd duplication.
        await runRedirect('ls >>/tmp/example 2>&1 ');
        await contents('/tmp/example', 'seed\n' + listing);

        if (grep) {
            // Produce a real diagnostic and check that only fd 2 moved.
            await startDialog('grep');
            await request(page, 'aux-eof');
            await page.keyboard.type('[');
            assert(await drawn("grep '['"));
            await newFile(250, 226, 'errors');
            assert(await drawn("grep '[' 2>/errors"));
            await page.keyboard.press('Enter');
            assert.deepEqual(await finish('stderr'), { status: 2, output: "grep '[' 2>/errors\n", error: '' });
            await contents('/errors', 'grep: RE error 49: [ ] imbalance.\n');
        }

        // Popups must allow Stop before mouse-up, including teardown of
        // an inserted hierarchical menu and its saved screen bits.
        await redirect();
        await page.mouse.move(...point(150, 145));
        await page.mouse.down();
        try {
            await page.waitForTimeout(300);
            assert.equal(await request(page, 'aux-stop'), true);
            assert.equal(await request(page, 'app'), 'Finder');
        } finally {
            await page.mouse.up();
        }
        await redirect();
        await drag(150, 145, 150, 193);
        await runRedirect('ls >/dev/null');
        await contents('/dev/null', '');
        assert.deepEqual(await request(page, 'aux-shell', 'echo console >/dev/console'),
                         { status: 0, output: 'console\n', error: '' });
        assert(await until(() => request(page, 'windows').then(ws => ws.some(w => w.title === 'Desktop')), 15000));
        console.log('PASS Commando controls, file selection, redirection and cancellation');
    }
    if (probe)
        assert.deepEqual(await request(page, 'aux-exec', '/bin/probe'),
                         { status: 9, output: 'ok', error: '' });
    const r = await request(page, 'aux-shell', 'echo one | grep one | cat; expr 6 + 7; exit 23');
    console.log('result', r);
    assert.deepEqual(r, { output: 'one\n13\n', status: 23, error: '' });
    assert.deepEqual(await request(page, 'aux-shell', 'echo one | cat | cat'),
                     { output: 'one\n', status: 0, error: '' });
    let listing = await request(page, 'aux-shell', 'ls /bin | grep cat');
    let output = listing.output;
    for (let n = 0; listing.status === -1 && n < 30; n++) {
        listing = await request(page, 'aux-poll');
        output += listing.output;
    }
    assert.equal(listing.status, 0);
    assert.equal(output, 'cat\n');
    assert.equal((await request(page, 'aux-shell')).status, -1);
    const reply = await request(page, 'aux-input', 'echo ready\n');
    assert.equal(reply.output, 'ready\n');
    assert.equal((await request(page, 'aux-input', 'exit 42\n')).status, 42);
    assert.equal((await request(page, 'aux-shell', 'while :; do :; done')).status, -1);
    assert.equal(await request(page, 'app'), 'Finder');
    assert.equal(await request(page, 'aux-reset'), true);
    console.log('PASS A/UX under Finder');
} finally {
    await close();
}

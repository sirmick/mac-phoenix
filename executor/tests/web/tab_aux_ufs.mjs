// Private Q800 or ext2 developer disk. The browser reads a File directly, outside the web root.
import path from 'node:path';
import assert from 'node:assert/strict';
import { open, firstFrame, request, until, pickSystem } from './harness.mjs';

const [dir, image, disk, ...flags] = process.argv.slice(2);
const local = flags.includes('--local');
const ext2 = disk.endsWith('.ext2');
const prefix = '/api/sync/overlays/' + (ext2 ? 'aux-ext2-' : 'aux-tree-');
const system = path.basename(image);
const { page, close } = await open(dir, { log: false, ...(local ? {
    images: path.dirname(image), include: [system],
    query: 'local=1&disk=disks/' + encodeURIComponent(system) + '&system=' + encodeURIComponent(system),
} : {}) });
const transfers = [], uploads = [];
page.on('request', req => {
    if (!req.url().includes(prefix)) return;
    transfers.push(req.method());
    if (ext2 && req.method() === 'POST') uploads.push(req.postDataBuffer().length);
});
try {
    if (!local) {
        await firstFrame(page);
        await page.setInputFiles('#add', image);
        await firstFrame(page);
        await pickSystem(page, system);
    }
    for (const reload of [false, true]) {
        if (reload) await page.reload();
        await firstFrame(page, 60000);
        assert(await until(async () => (await request(page, 'app')) === 'Finder', 30000));
        // Finder can be foreground before System 7 shows its shutdown alert.
        if (reload && local) {
            let pressed = false;
            assert(await until(async () => {
                const visible = (await request(page, 'windows')).filter(w => w.visible);
                const dialogs = visible.filter(w => w.kind === 2);
                if (!dialogs.length) return visible.some(w => w.title === 'Desktop');
                if (!pressed && dialogs.length === 1 && dialogs[0].title === "Please Don't Get this Often") {
                    await page.locator('#screen').focus();
                    await page.keyboard.press('Enter');
                    pressed = true;
                }
                return false;
            }, 5000), 'Finder Desktop still missing or blocked after local reload');
        }
        await page.evaluate(() => {
            const el = document.createElement('input');
            el.type = 'file';
            el.id = 'ufs';
            document.body.appendChild(el);
        });
        await page.setInputFiles('#ufs', disk);
        const mount = () => page.evaluate(() =>
            executor.request('aux-mount', document.querySelector('#ufs').files[0]));
        const mounted = await mount();
        assert.equal(mounted, true, mounted.error);
        const db = await page.evaluate(async () =>
            (await indexedDB.databases()).some(d => d.name === 'executor-aux-ufs'));
        assert.equal(db, local && !ext2);
        if (reload) assert.equal(transfers.filter(m => m === 'GET').length, local ? 0 : 2);
        // df can exit zero after a failed statfs. Require a root row
        // with consistent KiB counts, both on first mount and on reload.
        const report = await shell(page, 'df -B /tmp');
        const row = report.match(/^\S+\s+(\d+)\s+(\d+)\s+(\d+)\s+\d+%\s+\/\s*$/m);
        assert(row && +row[1] > 0 && +row[1] === +row[2] + +row[3], report);
        if (flags.includes('--gcc')) {
            // A private ext2 copy containing the native bootstrap output.
            const cmd = reload ? 'cd /tmp/bootstrap && ./web; echo web=$?' :
                "cd /tmp/bootstrap; echo 'int main(){return 47;}' >web.c; " +
                "./xgcc -v -B/tmp/bootstrap/ web.c -o web && ./web; echo web=$?";
            const output = await shell(page, cmd);
            if (!reload) {
                assert.match(output, /\/tmp\/bootstrap\/cpp /);
                assert.match(output, /\/tmp\/bootstrap\/cc1 /);
            }
            assert.match(output, /web=47/);
            console.log(reload ? 'PASS reloaded program returned 47' : 'PASS stage 3 built a program returning 47');
            assert.equal(await request(page, 'aux-reset'), true);
            continue;
        }
        let cmd = reload ? 'cat /tmp/ufs-test' : 'rm /tmp/payload && echo hello >/tmp/ufs-test';
        if (ext2) {
            // Check atime before cat can read the file on reload.
            if (reload) await shell(page, 'cd /tmp && ./stamp check');
            const prefix = 'n'.repeat(254);
            if (reload) cmd = `cd /tmp && cat ${prefix} ${prefix}f && cat sym && rm sym && cat ufs-test`;
            else cmd += ' && ln /tmp/ufs-test /tmp/peer && echo linked >/tmp/peer' +
                        ' && chmod 640 /tmp/peer && chown 123 /tmp/peer && chgrp 45 /tmp/peer && rm /tmp/peer' +
                        ' && ln -s ufs-test /tmp/sym' +
                        ` && cd /tmp && echo short >${prefix} && echo full >${prefix}f`;
        }
        if (!reload) await pipeTest(page);
        const output = await shell(page, cmd);
        if (ext2 && !reload) {
            const stamp = `#include <sys/types.h>
#include <sys/stat.h>
long t[]={111,123,222,456};
main(argc) int argc; {
    struct stat s;
    if(argc==1 && utimes("sym",t))return 1;
    return stat("ufs-test",&s) || s.st_atime!=111 || s.st_mtime!=222;
}`;
            await shell(page, `cd /tmp && echo '${stamp}' >stamp.c && cc stamp.c -o stamp && ./stamp`);
        }
        if (ext2) assert.match(await shell(page, 'ls -ln /tmp/ufs-test'), /^-rw-r-----\s+1\s+123\s+45\s+7\s/);
        if (reload) assert.equal(output, ext2 ? 'short\nfull\nlinked\nlinked\n' : 'hello\n');
        assert.equal(await request(page, 'aux-sync'), true);
        assert.equal(transfers.includes('POST'), !local);
        if (local) assert.deepEqual(transfers, []);
        if (reload) {
            let job = await request(page, 'aux-exec', '/mac/bin/CommandShell');
            assert.equal(job.status, -1, job.error);
            assert(await until(async () => {
                job = await request(page, 'aux-poll');
                if (job.error) throw Error(job.error);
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
            if (ext2) {
                await type('cd /tmp');
                await type("echo 'int value(){return 44;}' > value.c");
                await type('echo edit-saved', 'edit-saved');
                assert.equal(await request(page, 'aux-reset'), true);
                assert.equal(await mount(), true);
                const result = await shell(page, 'cd /tmp && make && ./sum; echo result=$?');
                assert.match(result, /cc -O -c value.c/);
                assert.doesNotMatch(result, /cc -O -c main.c/);
                assert.match(result, /result=44/);
                assert.match(await shell(page, 'cd /tmp && make'), /up to date/);
            }
        }
        assert.equal(await request(page, 'aux-reset'), true);
    }
} finally {
    await close();
}

async function shell(page, cmd) {
    let r = await request(page, 'aux-shell', cmd);
    let output = r.output;
    for (let i = 0; i < 100 && r.status === -1; ++i) {
        r = await request(page, 'aux-poll');
        output += r.output;
    }
    assert.equal(r.status, 0, r.error || output);
    return output;
}

async function pipeTest(page) {
    // dd consumes 1021 bytes at a time while cat writes 4096. Use an odd
    // binary length to catch a lost tail. Apple's cmp checks every byte.
    const size = 3 * 1024 * 1024 + 137;
    await page.evaluate(async n => {
        const data = new Uint8Array(n);
        let state = 42;
        for (let i = 0; i < n; ++i) {
            state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
            data[i] = state >>> 24;
        }
        await executor.request('write', ['/tmp/payload', data]);
    }, size);
    const load = () => request(page, 'aux-load', '/tmp/payload /tmp/payload');
    if (local) {
        assert.equal(await load(), true);
    } else {
        // The failed upload must remain retryable, including across a
        // failed reset. The pipeline below reads the original payload.
        const routePattern = '**' + prefix + '*';
        await page.route(routePattern, route => route.fulfill({ status: 503 }));
        assert.match((await load()).error, /503/);
        assert.match((await request(page, 'aux-reset')).error, /503/);
        await page.unroute(routePattern);
        assert.equal(await request(page, 'aux-sync'), true);
    }
    if (ext2 && !local) {
        // The multi-megabyte payload is still present. A small second
        // file should cost just its data and changed metadata blocks.
        const start = uploads.length;
        await shell(page, 'echo tiny >/tmp/tiny');
        const bytes = uploads.slice(start).reduce((a, b) => a + b, 0);
        console.log('small edit after 3 MiB import', bytes, 'uploaded bytes');
        assert(bytes > 0 && bytes < 64 * 1024);
    }
    // Direct boot puts the System disk first. Standalone has executor
    // and Host above it on the private 7.6.1 desktop.
    await page.waitForTimeout(3000);
    const box = await page.locator('#screen').boundingBox();
    const diskOpen = async () => (await request(page, 'windows'))
        .some(w => w.visible && w.title && !['Desktop', 'executor', 'Host'].includes(w.title));
    assert(!await diskOpen());
    const start = performance.now();
    let r = await request(page, 'aux-shell', 'cat /tmp/payload | dd bs=1021 | cmp - /tmp/payload');
    let output = r.output;
    assert.equal(r.status, -1, JSON.stringify(r));
    const latencies = [];
    let opened = false;
    await page.mouse.dblclick(box.x + box.width * 600 / 640, box.y + box.height * (local ? 51 : 155) / 480);
    assert(await until(async () => {
        const t = performance.now();
        assert.equal(await request(page, 'app'), 'Finder');
        latencies.push(Math.round(performance.now() - t));
        const visible = await diskOpen();
        r = await request(page, 'aux-poll');
        if (visible && r.status === -1 && !opened) {
            console.log('opened disk during transfer at', Math.round(performance.now() - start), 'ms');
            opened = true;
        }
        output += r.output;
        return r.status !== -1;
    }, 60000, 50), 'transfer stalled');
    latencies.sort((a, b) => a - b);
    console.log('elapsed', Math.round(performance.now() - start), 'ms, polls', latencies.length,
        'median', latencies[latencies.length >> 1], 'max', latencies.at(-1), JSON.stringify(output));
    assert.equal(r.status, 0, r.error + output);
    assert.equal(output, '3081+1 blocks in\n3081+1 blocks out\n');
    assert(opened, 'disk did not open while the pipeline was running');
}

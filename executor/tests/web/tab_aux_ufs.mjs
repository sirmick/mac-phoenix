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
            assert.equal(await request(page, 'app'), 'CommandShell');
        }
        assert.equal(await request(page, 'aux-reset'), true);
    }
} finally {
    await close();
}

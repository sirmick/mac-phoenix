// Run the same probe through the production browser overlay in a Worker.
// Intercept requests locally. The synthetic ext2 image stays a File.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {launch} from '../../../executor/tests/web/harness.mjs';

const [dir, disk] = process.argv.slice(2);
const browser = await launch();
try {
    const page = await browser.newPage();
    const origin = 'http://localhost';
    await page.route(origin + '/**', route => {
        const name = new URL(route.request().url()).pathname.slice(1);
        if (!name) return route.fulfill({
            headers: {'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp'},
            contentType: 'text/html', body: '<input type="file">'
        });
        if (name === 'overlay.js')
            return route.fulfill({path: fileURLToPath(new URL('../../../executor/web/overlay.js', import.meta.url))});
        if (name === 'worker.js') return route.fulfill({headers: {'Cross-Origin-Embedder-Policy': 'require-corp'}, contentType: 'text/javascript', body: `
            importScripts('overlay.js');
            self.onmessage = ({data}) => {
                const ov = Overlay.open('probe', data, 'probe');
                const changes = [];
                Overlay.onFlush = o => {
                    if (o.pending.size) changes.push(o.pending.size);
                    o.pending.clear();
                };
                self.Module = {
                    preRun: [() => {
                        Module.FS.mkdir('/images');
                        Module.FS.mount(OVERLAYFS, {overlays: [ov]}, '/images');
                    }],
                    print: line => postMessage({line}),
                    printErr: line => postMessage({line}),
                    onAbort: reason => postMessage({error: String(reason)}),
                    onExit: code => postMessage({code, changes})
                };
                importScripts('probe.js');
            };
        `});
        if (!['probe.js', 'probe.wasm'].includes(name)) return route.abort();
        return route.fulfill({path: path.join(dir, name)});
    });
    await page.goto(origin);
    await page.setInputFiles('input', disk);
    page.on('console', msg => console.log(msg.text()));
    const result = await page.evaluate(() => new Promise((resolve, reject) => {
        const worker = new Worker('worker.js');
        worker.onerror = e => reject(Error(e.message));
        worker.onmessage = ({data}) => {
            if (data.error) reject(Error(data.error));
            if (data.line) console.log(data.line);
            if ('code' in data) resolve(data);
        };
        worker.postMessage(document.querySelector('input').files[0]);
    }));
    console.log('dirty blocks per flush', result.changes);
    assert.equal(result.changes[1], 2);
    process.exitCode = result.code;
} finally {
    await browser.close();
}

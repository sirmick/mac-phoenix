// Long, opt-in bootstrap in a Chromium worker. Only the test executable
// and its wasm module are served. The private disk stays a browser File.
import assert from 'node:assert/strict';
import path from 'node:path';
import { launch } from './harness.mjs';

const [dir, disk] = process.argv.slice(2);
const browser = await launch();
try {
    const page = await browser.newPage();
    const origin = 'http://localhost';
    await page.route(origin + '/**', route => {
        const name = new URL(route.request().url()).pathname.slice(1);
        if (!name) return route.fulfill({contentType: 'text/html', body: '<input type="file">'});
        if (name === 'worker.js') return route.fulfill({contentType: 'text/javascript', body: `
            self.onmessage = ({data}) => {
                self.Module = {
                    arguments: ['/disk/aux'],
                    preRun: [() => {
                        const fs = Module.FS;
                        fs.mkdir('/disk');
                        fs.mount(Module.WORKERFS, {blobs: [{name: 'aux', data}]}, '/disk');
                    }],
                    print: line => postMessage({line}),
                    printErr: line => postMessage({line}),
                    onAbort: reason => postMessage({error: String(reason)}),
                    onExit: code => postMessage({code})
                };
                importScripts('executor_aux_gcc.js');
            };
        `});
        if (!['executor_aux_gcc.js', 'executor_aux_gcc.wasm'].includes(name)) return route.abort();
        return route.fulfill({path: path.join(dir, name)});
    });
    page.on('console', msg => console.log(msg.text()));
    await page.goto(origin);
    await page.setInputFiles('input', disk);
    const code = await page.evaluate(() => new Promise((resolve, reject) => {
        const worker = new Worker('worker.js');
        worker.onerror = e => reject(Error(e.message));
        worker.onmessage = ({data}) => {
            if (data.error) reject(Error(data.error));
            if (data.line) console.log(data.line);
            if ('code' in data) resolve(data.code);
        };
        worker.postMessage(document.querySelector('input').files[0]);
    }));
    assert.equal(code, 0);
} finally {
    await browser.close();
}

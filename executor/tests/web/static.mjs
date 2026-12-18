// Loopback fixture for a static host with plain byte ranges, no special
// headers, and no Go routes. Serve only the requested catalog and page.
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import crypto from 'node:crypto';

export async function startStatic(dir, { images, include }) {
    const library = [];
    for (const name of include) {
        const file = path.join(images, name);
        const hash = crypto.createHash('sha256');
        for await (const chunk of fs.createReadStream(file))
            hash.update(chunk);
        library.push({ ...JSON.parse(fs.readFileSync(file + '.json')), url: 'disks/' + encodeURIComponent(name),
                       size: fs.statSync(file).size, sha256: hash.digest('hex') });
    }
    const api = [], ranges = [];
    const server = http.createServer((req, res) => {
        const url = new URL(req.url, 'http://localhost').pathname.slice(1) || 'index.html';
        const disk = library.find((d) => d.url === url);
        if (url.startsWith('api/') || url === 'relay')
            api.push(url);
        if (url === 'library.json') {
            res.setHeader('Content-Type', 'application/json');
            return res.end(JSON.stringify(library));
        }
        const file = disk ? path.join(images, decodeURIComponent(path.basename(url))) : path.join(dir, url);
        if ((!disk && !/^[\w.-]+$/.test(url)) || !fs.statSync(file, { throwIfNoEntry: false })?.isFile())
            return res.writeHead(404).end();
        const size = fs.statSync(file).size;
        const match = /^bytes=(\d+)-(\d+)$/.exec(req.headers.range);
        const [start, end] = match ? match.slice(1).map(Number) : [0, size - 1];
        if (match) {
            ranges.push([start, end]);
            res.setHeader('Content-Range', `bytes ${start}-${end}/${size}`);
        }
        const mime = { js: 'text/javascript', html: 'text/html', wasm: 'application/wasm', css: 'text/css' };
        res.writeHead(match ? 206 : 200, { 'Content-Type': mime[path.extname(file).slice(1)] || 'application/octet-stream',
                                          'Content-Length': end - start + 1 });
        fs.createReadStream(file, { start, end }).pipe(res);
    });
    await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
    return { url: 'http://127.0.0.1:' + server.address().port, api, ranges, library, stop: () => server.close() };
}

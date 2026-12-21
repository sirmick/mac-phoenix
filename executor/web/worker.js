// The Worker side: runs executor-web.js (web_main.cpp) and draws its
// frames on the page's OffscreenCanvas.
//
// The module loads as soon as the Worker exists (noInitialRun), while the
// page is still fetching disks; 'start' mounts them and calls main.
//
// Disks: a disk image on the server comes as a description, read as
// needed (overlay.js: RemoteImage); an uploaded one is mounted from the
// page's File without copying. Both are writable through a copy-on-write
// overlay in memory (overlay.js: OVERLAYFS at /uploads; the images
// themselves are never written). Anything else uploaded (an application in
// MacBinary) is copied into Executor's own volume, in "executor:Uploads".
//
// Direct boot uses only disk overlays with separate keys. /executor holds
// scratch configuration and is never mounted, scanned or synced in this mode.
//
// The server (executor/server) keeps it all (sync.js: Store): a server
// disk's overlay comes from it before Executor mounts the disk, and
// Executor's volume is restored from it; both are saved there about every
// second and when Executor flushes; what is left for when the
// page goes, in a beacon the page holds ('beacons'). The page in control
// says it is there (sessionBeat); while another tab watches, the screen
// goes to the server for it, a PNG a second.
'use strict';

let canvas = null, ctx = null;
const IMAGE = /\.(img|image|dsk|hfs|iso|toast|cdr)$/i;
const CD = /\.(iso|toast|cdr)$/i;

self.Module = {
    // Emscripten pthreads must load the module, not this page's bootstrap.
    mainScriptUrlOrBlob: new URL('executor-web.js', self.location.href).href,
    // Drawing: frames, pixels drawn, ms in the front end (web_main.cpp)
    // and here; the page's 'stats' request.
    stats: { frames: 0, pixels: 0, hostMs: 0, drawMs: 0 },
    screen: { width: 0, height: 0 },    // the Mac's, as the page last heard it
    arguments: [],
    input: [],          // [kind, a, b] events; web_main.cpp takes them
    requests: [],       // [id, op, arg]; answered at the next event call
    print: (t) => console.log(t),
    printErr: (t) => {
        lastErr = t;
        console.log(t);
    },
    // What changed: rects [top, left, bottom, right]..., their RGBA pixels
    // one after another (web_main.cpp).
    onRects(width, height, rects, rgba, macWidth, macHeight) {
        const t0 = performance.now();
        const resized = canvas.width !== width || canvas.height !== height;
        if (resized) {
            canvas.width = width;
            canvas.height = height;
        }
        // Report the first frame and changes to either the Mac mode or
        // the presentation size. Sharpness alone can resize the latter.
        if (!Module.stats.frames || resized || macWidth !== Module.screen.width || macHeight !== Module.screen.height) {
            Module.screen = { width: macWidth, height: macHeight };
            postMessage({ type: 'screen', width: macWidth, height: macHeight,
                          frameWidth: width, frameHeight: height });
        }
        let at = 0, pixels = 0;
        for (let i = 0; i < rects.length; i += 4) {
            const [top, left, bottom, right] = rects.subarray(i, i + 4);
            const w = right - left, h = bottom - top, n = w * h * 4;
            const image = new ImageData(new Uint8ClampedArray(rgba.subarray(at, at + n)), w, h);
            ctx.putImageData(image, left, top);
            at += n;
            pixels += w * h;
        }
        Module.stats.frames++;
        Module.stats.pixels += pixels;
        Module.stats.drawMs += performance.now() - t0;
        postMessage({ type: 'frame' });
    },
    onBuild(id) {
        postMessage({ type: 'build', id });
    },
    onCursor(data, mask, hotX, hotY, visible) {
        postMessage({ type: 'cursor', data, mask, hotX, hotY, visible });
    },
    // The emulator thread's busy share (0..1), each half second
    // (web_main.cpp js_cpu), and the memory estimate: the page's meters.
    onCpu(busy, ram) {
        Module.stats.cpu = busy;
        postMessage({ type: 'cpu', busy, memory: memoryUse(ram) });
    },
    // 48 kHz big-endian 16-bit stereo -> interleaved floats for the page.
    onAudio(bytes) {
        const n = bytes.length >> 1;
        const out = new Float32Array(n);
        for (let i = 0; i < n; i++) {
            const v = (bytes[2 * i] << 8) | bytes[2 * i + 1];
            out[i] = (v > 32767 ? v - 65536 : v) / 32768;
        }
        postMessage({ type: 'audio', samples: out }, [out.buffer]);
    },
    onReply(id, result) {
        if (auxReplies.has(id)) {
            auxReplies.get(id)(result);
            auxReplies.delete(id);
            return;
        }
        // An eject that went (or had no volume to unmount): the image out too.
        const name = ejecting.get(id);
        ejecting.delete(id);
        if (name !== undefined && (result === 0 || result === -35))
            ejected(name, true);
        postMessage({ type: 'reply', id, result });
    },
    // A disk image's volumes gone (executor/host/images.cpp: ejected here or by the Finder).
    onEjected(path) {
        ejected(path.replace(/^\/uploads\//, ''));
    },
    // A disk's System Folder additions copied into Executor's System
    // (web_main.cpp): the page says what takes a restart.
    onAdditions(path, what) {
        postMessage({ type: 'additions', name: path.replace(/^\/uploads\//, ''), ...what });
    },
    onExit(code) {
        console.log(`[web] Executor exited (${code})`);
        Log.flush();
        if (code)
            stopped(`exited (${code})`);
        postMessage({ type: 'exit', code });
    },
    // (web_main.cpp: Executor's fatal error alert is up in the guest)
    onFatal(message) {
        fatal = message;
        stopped(message);
    },
    onAbort(what) {
        console.error(`[web] Executor aborted: ${what}`);
        stopped(`aborted: ${what || lastErr}`);
    },
};

// Executor stopped by an error (a fatal one of its own, an abort, the wasm
// trapping: an access out of bounds): the page says so, once, and stays.
// The reason: Executor's fatal message when there was one (an abort or a
// trap may follow it).
let fatal = '', lastErr = '', stoppedSaid = false;     // (lastErr: what an abort said)
function stopped(what) {
    if (stoppedSaid)
        return;
    stoppedSaid = true;
    postMessage({ type: 'stopped', reason: fatal || what });
}
// (the module's errors only: the wasm trapping, or Emscripten's abort;
// Asyncify resumes it from timers and promises)
function moduleError(error) {
    if (error instanceof WebAssembly.RuntimeError || (typeof ABORT !== 'undefined' && ABORT))
        stopped(String(error && error.message || error));
}
self.addEventListener('error', (e) => moduleError(e.error || e.message));
self.addEventListener('unhandledrejection', (e) => moduleError(e.reason));

importScripts('log.js', 'overlay.js', 'sync.js', 'net.js');

// An image's overlay is for exactly this version of it: its content id
// when the server said it (ids: name -> id), else its name, size and time
// (main.js computes the same, for Revert).
let ids = {};
let direct = false, local = false;
function imageKey(f) {
    const key = (ids[f.name] ? `${f.name}-${ids[f.name]}` : `${f.name}-${f.size}-${f.lastModified}`).replace(/[^\w.-]/g, '_');
    return direct ? key + '.direct' : key;
}
let overlays = [];

Module.noInitialRun = true;
const runtimeReady = new Promise((resolve) => { Module.onRuntimeInitialized = resolve; })
    .then(() => progress('module', { state: 'done', detail: 'ready' }));

// How far the start has got (main.js: Loading): a step's state, detail,
// bytes.
const progress = (step, what) => postMessage({ type: 'progress', step, ...what });

// The download's bytes counted as WebAssembly reads them (a few times a
// second to the page). Compressed in transit, Content-Length is the
// compressed size; executor/server says the real one (X-Decoded-Length).
function counted(res) {
    const total = Number(res.headers.get('X-Decoded-Length'))
        || (res.headers.get('Content-Encoding') ? 0 : Number(res.headers.get('Content-Length')) || 0);
    if (!res.body || typeof TransformStream === 'undefined')
        return res;
    let got = 0, last = -Infinity;
    const body = res.body.pipeThrough(new TransformStream({
        transform(chunk, out) {
            got += chunk.byteLength;
            if (performance.now() - last > 150) {
                last = performance.now();
                progress('module', { got, total });
            }
            out.enqueue(chunk);
        },
        flush() {
            progress('module', { got, total });
            progress('module', { detail: `${(got / 1e6).toFixed(0)} MB: compiling…` });
        },
    }));
    return new Response(body, { status: res.status, statusText: res.statusText, headers: res.headers });
}

// The module, from Cache Storage when it is current: revalidated with its
// ETag (a 304 costs nothing), downloaded again only when it changed. Not
// left to the browser's HTTP cache, which a proxy's headers can defeat.
const WASM = 'executor-web.wasm';
async function wasmResponse() {
    const url = new URL(WASM, location.href).href;
    let cache = null, cached = null;
    try {
        cache = await caches.open('executor');
        cached = await cache.match(url);
    } catch { }                                  // no Cache Storage: no cache
    const etag = cached && cached.headers.get('ETag');
    let res;
    try {
        res = await fetch(url, { cache: 'no-store', credentials: 'same-origin',
                                 headers: etag ? { 'If-None-Match': etag } : {} });
    } catch (e) {
        if (cached) {
            progress('module', { detail: 'from this browser (offline): compiling…' });
            return cached;                       // offline: what we have
        }
        throw e;
    }
    if (res.status === 304 && cached) {
        progress('module', { detail: 'from this browser: compiling…' });
        return cached;
    }
    if (!res.ok)
        throw new Error(`${res.status} ${res.statusText}`);
    // Kept as it streams (awaited, the put would read it all first: no
    // progress until the end).
    if (cache && res.headers.get('ETag'))
        cache.put(url, res.clone()).catch((e) => console.log(`[web] ${WASM} not cached: ${e}`));
    return counted(res);
}
Module.instantiateWasm = (imports, receive) => {
    progress('module', { detail: 'downloading…' });
    wasmResponse()
        .then((res) => WebAssembly.instantiateStreaming(res, imports))
        .then((r) => receive(r.instance, r.module))
        .catch((e) => {
            console.log(`[web] cannot load ${WASM}: ${e}`);
            progress('module', { state: 'error', detail: `cannot load it: ${e.message || e}` });
        });
    return {};                                   // asynchronous
};
importScripts('executor-web.js');

// ---- Executor's own volume (/executor), kept by the server ----
// Per System choice (the page's volumeKey): restored into memory before
// main, saved with its manifest (every folder, every file's size, time
// and SHA-256; sync.js, Store).
const VOLUME = '/executor';

// What Executor holds, in bytes (the bar's memory meter; an estimate): the
// module's heap (the Mac's RAM, given, is in it), the disk images' chunks
// read from the server (RemoteImage) and their changes (Overlay), and the
// files in its volume (their sizes, from scanVolume's walk: storeVolume's,
// or one here when that is more than VOLUME_EVERY old). Not counted: the
// browser's own (the page, the Worker's JavaScript, uploaded Files).
const VOLUME_EVERY = 5000;
let volumeBytes = 0, volumeAt = -Infinity;
function memoryUse(ram) {
    const heap = HEAP8.buffer.byteLength;
    let caches = 0, changes = 0;
    for (const o of overlays) {
        if (o.image instanceof RemoteImage)
            for (const c of o.image.memory.values())
                caches += c.byteLength;
        changes += o.data.bytes.byteLength;
    }
    if (!direct && performance.now() - volumeAt > VOLUME_EVERY)
        scanVolume();
    const volume = volumeBytes;
    return { heap, ram, caches, changes, volume, total: heap + caches + changes + volume };
}

// Not kept: System 7.5's "Shutdown Check", which it makes at startup and
// deletes at Shut Down; a tab never shuts down, and restored it would
// bring up the improper-shutdown alert.
const NOT_KEPT = new Set([`${VOLUME}/Shutdown Check`, `${VOLUME}/%Shutdown Check`]);
let saved = { dirs: [], files: {} };

function scanVolume() {
    const dirs = [], files = {};
    const walk = (dir) => {
        dirs.push(dir);
        for (const name of FS.readdir(dir)) {
            if (name === '.' || name === '..')
                continue;
            const path = `${dir}/${name}`;
            if (NOT_KEPT.has(path))
                continue;
            const st = FS.stat(path);
            if (FS.isDir(st.mode))
                walk(path);
            else if (FS.isFile(st.mode))
                files[path] = { size: st.size, mtime: st.mtime.getTime() };
        }
    };
    try { walk(VOLUME); } catch { }
    volumeBytes = Object.values(files).reduce((n, f) => n + f.size, 0);    // (memoryUse)
    volumeAt = performance.now();
    return { dirs, files };
}

// A file's resource fork and Finder info are "%NAME" beside its data fork,
// NAME, which Executor needs to see the file at all (localvolume
// appledouble.cpp). A volume saved without some data forks (a save of a
// volume only partly restored, before Store.restored: System's empty one
// among them, so web_main.cpp sideloaded the System again over the
// preferences) gets them back, empty, as most of a System Folder's are.
function recoverDataForks() {
    let n = 0;
    const walk = (dir) => {
        let names;
        try { names = FS.readdir(dir); } catch { return; }
        const here = new Set(names);
        for (const name of names) {
            if (name === '.' || name === '..')
                continue;
            const path = `${dir}/${name}`;
            const st = FS.stat(path);
            if (FS.isDir(st.mode))
                walk(path);
            else if (name.startsWith('%') && name.length > 1 && !here.has(name.slice(1))
                     && !here.has(`%${name}`)) {                // (a file named "%..." itself)
                FS.writeFile(`${dir}/${name.slice(1)}`, new Uint8Array(0));
                FS.utime(`${dir}/${name.slice(1)}`, st.mtime.getTime(), st.mtime.getTime());
                n++;
            }
        }
    };
    walk(VOLUME);
    if (n)
        console.log(`[web] Executor's disk: ${n} files without their data fork recovered (empty)`);
}

// ---- disks in and out while Executor runs (main.js: the Disks panel) ----
// The image's overlay opened, its changes fetched, then in /uploads;
// Executor mounts it at the running application's next event call
// ('mount': its OSErr is the reply). CDs read-only (mounted locked).
let cds = new Set();
const ejecting = new Map();         // request id -> image name
async function openImage(f, reset = false) {
    const o = Overlay.open(f.name, f, imageKey(f));
    // (with this browser's cached chunks of it, the ones the last starts read)
    const preload = o.image instanceof RemoteImage ? o.image.preload() : null;
    if (local && !cds.has(f.name))
        await LocalDisks.open(o, ids[f.name], reset);
    else if (Store.enabled && o.file.remote)
        await Store.overlayDown(o);
    else
        o.syncOff = true;               // an upload: this visit's
    await preload;
    return o;
}

async function insert(id, { file, cd, ids: more, additions }) {
    if (!IMAGE.test(file.name)) {
        // (an application restarts Executor: main.js)
        postMessage({ type: 'reply', id, result: { error: 'not a disk image' } });
        return;
    }
    Object.assign(ids, more || {});
    if (cd)
        cds.add(file.name);
    if (overlays.some((o) => o.name === file.name)) {           // in already
        postMessage({ type: 'reply', id, result: 0 });
        return;
    }
    let o;
    try {
        o = await openImage(file);
    } catch (e) {
        postMessage({ type: 'reply', id, result: { error: `${e.message || e}` } });
        return;
    }
    overlays.push(o);
    OVERLAYFS.add(o);
    reportImages();
    // A CD locked as --cdrom's are (ROMlib_locked_images).
    // Direct boot installs additions only during startup. Sideload can
    // import them on insertion when main.js marks the disk compatible.
    Module.requests.push([id, cds.has(file.name) ? 'mount-cd' : additions && !direct ? 'mount-additions' : 'mount',
                          `/uploads/${file.name}`]);
}

// Gone from the Mac: its changes to the server at once, out of /uploads;
// the page told. always: told even when it was never in (an eject of a
// disk with no volume).
async function ejected(name, always = false) {
    const o = overlays.find((x) => x.name === name);
    if (!o) {
        if (always)
            postMessage({ type: 'ejected', name });
        return;
    }
    if (local) {
        if (!saveLocal(o)) {
            postMessage({ type: 'ejectFailed', name });
            return; // keep the working copy accessible for Download
        }
        o.local?.file.close();
    }
    overlays = overlays.filter((x) => x !== o);
    try {
        if (Store.enabled && !o.syncOff) {
            await Store.round;          // (one running may have it in hand)
            await Store.overlayUp(o);
        }
    } catch (e) {
        console.log(`[web] ${name}: saving its changes at eject: ${e}`);
    }
    OVERLAYFS.remove(name);
    console.log(`[web] ${name} ejected`);
    reportImages();
    postMessage({ type: 'ejected', name });
}

// Which images have changes (the page marks them, offers their download).
function reportImages() {
    postMessage({ type: 'images', images: overlays.map((o) => ({
        name: o.name, modified: o.modified, changed: o.map.size * OVERLAY_BLOCK, writable: !cds.has(o.name),
        local, unsaved: !!o.saveError, onServer: Store.enabled && !o.syncOff })) });
}

// OPFS flushes in this worker. Keep pending blocks in memory if the disk
// fills up, so Download and a later retry can still rescue the edit.
function saveLocal(o) {
    try {
        LocalDisks.flush(o);
        if (o.saveError) {
            o.saveError = false;
            notice(`${o.name} saved in this browser again`);
        }
        return true;
    } catch (e) {
        if (!o.saveError)
            notice(`${o.name} NOT saved. Free space or download the disk before leaving. ${e.message}`);
        o.saveError = true;
        return false;
    }
}

// The overlays and the volume, to the server.
async function saveVolume() {
    if (local) {
        const ok = overlays.map(saveLocal).every(Boolean);
        reportImages();
        return ok;
    }
    if (!Store.enabled)
        return;
    if (overlays.length)
        reportImages();
    return Store.up(overlays, storeVolume);
}

// The volume as it is now, to the server (sync.js: Store); the files
// changed since the last round read and hashed.
async function storeVolume() {
    if (direct)
        return;
    const now = scanVolume();
    const files = {}, bytes = new Map();
    for (const [path, f] of Object.entries(now.files)) {
        const old = saved.files[path];
        if (old && old.size === f.size && old.mtime === f.mtime && old.sha) {
            files[path] = old;
            continue;
        }
        const data = FS.readFile(path);
        const sha = await Sync.sha256(data);
        bytes.set(sha, data);
        files[path] = { ...f, sha };
    }
    saved = { dirs: now.dirs, files };
    await Store.volumeUp(saved, bytes);
}

// Standalone: this tab is there, and in control (main.js; the Worker's
// timers run on in a background tab); who watches.
async function sessionBeat() {
    try {
        const res = await fetch(`api/session?id=${session}`, { method: 'POST', cache: 'no-store' });
        if (res.status === 401 || res.status === 403)
            postMessage({ type: 'claim', status: res.status });     // (main.js: reload)
        if (!res.ok)
            return;
        const s = await res.json();
        viewers = s.viewers;
        postMessage({ type: 'session', s });
    } catch { }
}

// Standalone: the page's beacon for if it goes now (sync.js: Store), when
// something changed; and the screen for whoever watches.
let beaconWrites = -1, viewers = 0, shotFrames = -1, shooting = false, session = '';
function storeBeacons() {
    const writes = overlays.reduce((n, o) => n + o.writes + o.sync.version, 0) + Store.flying.size;
    if (writes === beaconWrites)
        return;
    beaconWrites = writes;
    const items = Store.beacons(overlays);
    postMessage({ type: 'beacons', items }, items.map((i) => i.body.buffer));
}

async function sendScreen() {
    if (!viewers || shooting || !canvas || Module.stats.frames === shotFrames)
        return;
    shooting = true;
    shotFrames = Module.stats.frames;
    try {
        const png = await canvas.convertToBlob({ type: 'image/png' });
        await fetch(`api/session/screen?id=${session}`, { method: 'PUT', body: png, cache: 'no-store',
                                                          headers: { 'Content-Type': 'image/png' } });
    } catch { }
    shooting = false;
}

// The previous Worker of this origin's tab gone (a reload, a restart: it
// may still be saving the volume to the server, and restored from under
// it, this one would start on the state before). Its lock is held until
// the Worker ends; another tab keeps its own, so after a few seconds this
// one goes on regardless.
function previousGone() {
    if (!navigator.locks)
        return Promise.resolve();
    return new Promise((resolve) => {
        navigator.locks.request('executor-tab', { signal: AbortSignal.timeout(5000) }, () => {
            resolve();
            return new Promise(() => {});        // held while this Worker runs
        }).catch(() => resolve());
    });
}

async function start(m) {
    Module.screen = { width: m.width, height: m.height };
    if (m.log) {
        Log.start(m.log, 'worker');
        Log.onError = (text) => postMessage({ type: 'error', text });
    }
    progress('saved', { detail: 'the last session finishing its save…' });
    local = !!m.local;
    if (!local)
        await previousGone();
    progress('saved', { state: 'pending', detail: '' });
    canvas = m.canvas;
    ctx = canvas.getContext('2d');
    const images = m.files.filter((f) => IMAGE.test(f.name));
    const others = m.files.filter((f) => !IMAGE.test(f.name));
    direct = !!m.direct;
    const system = images.find((f) => f.name === m.system);
    if (local && !navigator.storage?.getDirectory)
        return stopped('Browser storage unavailable. Use HTTPS or localhost with storage enabled.');
    if (direct && !system)
        return stopped('Choose a startup disk in Disks or add a System image.');
    if (direct && !local && !system.remote)
        return stopped('Direct boot needs a startup disk served with byte ranges.');
    if (direct && others.length)
        return stopped('Direct boot accepts disk images only.');
    // CDs are mounted locked, as a Mac's are (their overlay stays empty).
    const args = ['--size', `${m.width}x${m.height}`,
                  ...images.flatMap((f) => [CD.test(f.name) || (m.cds || []).includes(f.name) ? '--cdrom' : '--disk',
                                            `/uploads/${f.name}`])];
    if (m.scale && m.scale !== 1)
        args.push('--scale', `${m.scale}`);
    if (system)
        args.push('--system', `/uploads/${m.system}`);
    if (direct)
        args.push('--direct-system');
    if (m.ppc)
        args.push('--ppc');
    for (const name of m.additions || [])
        if (images.some((f) => f.name === name))
            args.push('--additions', `/uploads/${name}`);
    if (m.ram)
        args.push('--ram', `${m.ram}`);
    if (m.depth)
        args.push('--depth', `${m.depth}`);
    if (m.logtraps) {
        args.push('--logtraps');
        if (m.logtraps !== '1')
            args.push('--logtraps-filter', m.logtraps);
        // Applications' calls come nested in the Toolbox's callbacks (the Finder's are all)
        args.push('--logtraps-nesting', m.nesting || '6');
    }
    if (m.debug)
        args.push('--debug', m.debug);
    if (m.ppcbreak)
        for (const spec of m.ppcbreak.split(';').filter(Boolean))
            args.push('--ppc-break', spec);
    Store.enabled = !local && !!m.standalone;
    if (local) {
        importScripts('local.js');
        await LocalDisks.acquire();
    }
    // Executor's disk on its way while the module may still be loading
    // (its files written once it is: volumeDown's ready). A connection that
    // drops (the server restarted under the download: "Content-Length ...
    // exceeds response Body") is tried again a few times; an HTTP error
    // is not.
    const volumeDown = !direct && m.volumeKey && Store.enabled ? (async () => {
        for (let attempt = 1; ; attempt++) {
            try {
                return await Store.volumeDown(m.volumeKey, runtimeReady);
            } catch (e) {
                if (!(e instanceof TypeError) || attempt === 4)
                    throw e;
                console.log(`[web] Executor's disk: ${e.message || e}; trying again`);
                await new Promise((r) => setTimeout(r, 1500 * attempt));
            }
        }
    })() : null;
    volumeDown?.catch(() => {});           // (awaited below)
    await runtimeReady;
    let savedNote = local ? 'in this browser' : Store.enabled ? '' : 'not kept: no server';
    if (Store.enabled && !direct)
        progress('saved', { detail: "Executor's disk, from the server…" });
    session = m.log || '';
    if (Store.enabled)
        setInterval(sessionBeat, 2000);
    Module.net.enable(!!m.relay);
    ids = m.ids || {};
    if (volumeDown) {
        try {
            const kept = await volumeDown;
            if (kept) {
                saved = kept;
                console.log(`[web] restored ${Object.keys(kept.files).length} files of the volume from the server`);
                recoverDataForks();
            }
            savedNote = kept ? `${Object.keys(kept.files).length} files on Executor's disk` : 'none yet';
        } catch (e) {
            notice(`Executor's disk: the server can't be reached (${e.message || e}): changes to it are not kept`);
            savedNote = "the server can't be reached: not kept";
            Store.volumeOff = true;
        }
    }
    Store.restored = true;          // (saved from now on: Store.restored)
    if (!direct)
        FS.mkdir('/host');  // Executor's "Host" volume
    cds = new Set([...(m.cds || []), ...images.map((f) => f.name).filter((n) => CD.test(n))]);
    if (Store.enabled && images.some((f) => f.remote))
        progress('saved', { detail: 'your changes to the disks…' });
    overlays = await Promise.all(images.map((f) => openImage(f, f.name === m.resetDisk)));        // (their requests at once)
    if (direct && Store.enabled) {
        const failed = overlays.find((o) => o.file.remote && o.syncOff);
        if (failed) {
            overlays = [];
            return stopped(`Could not restore ${failed.name}. Check the server and retry.`);
        }
    }
    progress('saved', { state: Store.volumeOff ? 'error' : 'done', detail: savedNote });
    // Mounted with none too: the Disks panel puts images in later.
    FS.mkdir('/uploads');
    FS.mount(OVERLAYFS, { overlays }, '/uploads');
    if (images.length)
        reportImages();
    if (others.length) {
        FS.mkdirTree(`${VOLUME}/Uploads`);
        const reader = new FileReaderSync();
        for (const f of others)
            FS.writeFile(`/executor/Uploads/${f.name}`,
                         new Uint8Array(reader.readAsArrayBuffer(f)));
    }
    progress('start', { detail: m.system ? `on ${m.system}` : "on Executor's own System" });
    if (local) {
        Overlay.onFlush = saveLocal;
        setInterval(saveVolume, STORE_EVERY);
    }
    Module.callMain(args);
    // Runs while Executor yields to the browser (about every frame).
    if (Store.enabled) {
        // A flush: the beacon as it is now (before the page hears of
        // anything after it), and the changes up at once.
        Overlay.onFlush = () => {
            storeBeacons();
            setTimeout(saveVolume);
        };
        setInterval(saveVolume, STORE_EVERY);
        setInterval(storeBeacons, 250);
        setInterval(sendScreen, 1000);
    }
}

// The base stays a local File. Save the upper tree in the same mode as
// the Mac disks, under a separate key so it can never merge into an image.
const auxReplies = new Map();
let auxDisk, auxQueue = Promise.resolve();
const auxDir = '/aux-ufs', auxChanges = '/aux-changes';

function auxCall(id, op, arg = '') {
    return new Promise(resolve => {
        auxReplies.set(id, resolve);
        Module.requests.push([id, op, arg]);
    });
}

async function auxStore(disk, bytes) {
    if (!disk.db) {
        if (!bytes) {
            const { version, size, reset, body } = await Sync.fetchBlocks(disk, 0);
            disk.version = version;
            // Revert clears the blocks but retains the previous size.
            if (!body.length && (!size || reset)) return;
            // The server returns sorted, contiguous records for a full
            // replacement. Only the last record can have padding.
            if (!Number.isSafeInteger(size) || size < 24 ||
                Math.ceil(size / OVERLAY_BLOCK) * SYNC_RECORD !== body.length)
                throw Error('invalid A/UX snapshot length');
            const view = new DataView(body.buffer);
            for (let i = 0; i * SYNC_RECORD < body.length; ++i) {
                const at = i * SYNC_RECORD;
                if (view.getUint32(at, true) !== i) throw Error('missing A/UX snapshot block');
                body.copyWithin(i * OVERLAY_BLOCK, at + 4, at + SYNC_RECORD);
            }
            return body.subarray(0, size);
        }
        const blocks = Array.from({ length: Math.ceil(bytes.length / OVERLAY_BLOCK) }, (_, i) => i);
        const snapshot = {
            key: disk.key, name: 'A/UX changes', size: bytes.length,
            getBlock: i => bytes.subarray(i * OVERLAY_BLOCK, (i + 1) * OVERLAY_BLOCK),
        };
        try {
            disk.version = await Sync.upload(snapshot, blocks, disk.version, true);
        } catch (e) {
            if (e instanceof SyncConflict) throw Error('A/UX snapshot changed on the server');
            throw e;
        }
        return;
    }
    return new Promise((resolve, reject) => {
        const tx = disk.db.transaction('trees', bytes ? 'readwrite' : 'readonly');
        const store = tx.objectStore('trees');
        const req = bytes ? store.put(bytes, disk.key) : store.get(disk.key);
        tx.oncomplete = () => resolve(req.result);
        tx.onabort = () => reject(tx.error);
    });
}

function closeAux(disk) {
    clearInterval(disk.timer);
    if (disk.blocks) {
        disk.blocks.local?.file.close();
        if (disk.attached) {
            FS.destroyNode(OVERLAYFS.root.contents[disk.blocks.name]);
            OVERLAYFS.remove(disk.blocks.name);
        }
    }
    disk.db?.close();
    if (disk.mounted) FS.unmount(auxDir);
    if (FS.analyzePath(auxChanges).exists) FS.unlink(auxChanges);
    auxDisk = null;
}

// Keep the UNIX volume off the Mac drive list. Its ext2 UUID selects
// the block overlay. Only the guest filesystem driver interprets its bytes.
async function mountExt2(id, file) {
    const uuid = new Uint8Array(await file.slice(1128, 1144).arrayBuffer());
    if (uuid.length !== 16 || !uuid.some(Boolean)) throw Error('missing ext2 UUID');
    const key = await Sync.digest(['aux-ext2', Sync.hex(uuid), file.size]);
    const blocks = Overlay.open('aux.ext2', file, 'aux-ext2-' + key);
    const disk = { blocks };
    try {
        if (local) await LocalDisks.open(blocks, key, false);
        else if (Store.enabled) {
            const { version, body } = await Sync.fetchBlocks(blocks, 0);
            if (body.length % SYNC_RECORD) throw Error('incomplete ext2 overlay');
            Sync.apply(blocks, body);
            blocks.pending.clear();
            blocks.sync.version = version;
        } else throw Error('no ext2 storage backend');
        OVERLAYFS.add(blocks);
        disk.attached = true;
        const result = await auxCall(id, 'aux-mount', '/uploads/' + blocks.name);
        if (result === true) {
            auxDisk = disk;
            disk.timer = setInterval(() => queueAux({ id: -1, op: 'aux-sync' }), 2000);
        }
        return result;
    } finally {
        if (!auxDisk) closeAux(disk);
    }
}

async function saveExt2(o) {
    if (local) return LocalDisks.flush(o);
    if (!o.pending.size) return;
    // The guest may keep writing while a staged upload awaits its next
    // request. Snapshot just this flush's blocks, and never rebase ext2
    // metadata onto another writer's version.
    const batch = new Map([...o.pending].map(i => [i, o.getBlock(i)]));
    o.pending.clear();
    try {
        const snapshot = { name: o.name, key: o.key, size: o.size, getBlock: i => batch.get(i) };
        o.sync.version = await Sync.upload(snapshot, [...batch.keys()], o.sync.version, false);
    } catch (e) {
        for (const i of batch.keys()) o.pending.add(i);
        if (e instanceof SyncConflict) throw Error('ext2 volume changed on the server');
        throw e;
    }
}

async function mountAux(id, file) {
    if (auxDisk) return { error: 'use aux-reset before changing disks' };
    if (file.name.endsWith('.ext2')) return mountExt2(id, file);
    const disk = { key: [file.name, file.size, file.lastModified] };
    if (Store.enabled) {
        disk.key = 'aux-tree-' + await Sync.digest(disk.key);
    } else if (local) {
        disk.db = await new Promise((resolve, reject) => {
            const req = indexedDB.open('executor-aux-ufs', 1);
            req.onupgradeneeded = () => req.result.createObjectStore('trees');
            req.onerror = () => reject(req.error);
            req.onsuccess = () => resolve(req.result);
        });
    } else {
        return { error: 'no A/UX storage backend' };
    }
    try {
        const bytes = await auxStore(disk);
        FS.mkdirTree(auxDir);
        FS.mount(FS.filesystems.WORKERFS, { blobs: [{ name: 'disk', data: file }] }, auxDir);
        disk.mounted = true;
        if (bytes) {
            FS.writeFile(auxChanges, bytes);
            disk.saved = FS.stat(auxChanges).ino;
        }
        const result = await auxCall(id, 'aux-mount', auxDir + '/disk\n' + auxChanges);
        if (result === true) {
            auxDisk = disk;
            disk.timer = setInterval(() => queueAux({ id: -1, op: 'aux-sync' }), 2000);
        }
        return result;
    } finally {
        if (!auxDisk) closeAux(disk);
    }
}

async function saveAux() {
    if (auxDisk.blocks) return saveExt2(auxDisk.blocks);
    if (!FS.analyzePath(auxChanges).exists) return;
    // Each successful C++ snapshot replaces the file by rename.
    const ino = FS.stat(auxChanges).ino;
    if (ino === auxDisk.saved) return;
    await auxStore(auxDisk, FS.readFile(auxChanges));
    auxDisk.saved = ino;
}

function queueAux({ id, op, arg }) {
    auxQueue = auxQueue.then(async () => {
        if (op === 'aux-mount') {
            if (!(arg instanceof File)) return { error: 'select a local A/UX disk File' };
            return mountAux(id, arg);
        }
        if (op === 'aux-reset' && auxDisk) {
            // Quiesce before saving. Keep the tree mounted
            // on failure so aux-sync can retry it.
            const stopped = await auxCall(id, 'aux-stop');
            if (stopped !== true) return stopped;
            await saveAux();
        }
        const result = await auxCall(id, op, arg);
        if (auxDisk) {
            await saveAux();
            if (op === 'aux-reset' && result === true) closeAux(auxDisk);
        }
        return result;
    }).catch(e => ({ error: 'A/UX storage: ' + e.message })).then(result => {
        if (id !== -1) postMessage({ type: 'reply', id, result });
        else if (result !== true) console.warn(result);
        return result;
    });
}

self.onmessage = (e) => {
    const m = e.data;
    if (m.type === 'start') {
        start(m).catch((e) => stopped(e.message || String(e)));
    } else if (m.type === 'save') {
        // The page is going away, or restarting (it waits for the reply).
        const save = saveVolume();
        const savingAux = !!auxDisk;
        if (savingAux) queueAux({ id: -1, op: 'aux-sync' });
        Promise.all([save, savingAux ? auxQueue : true]).then(([ok, synced]) =>
            postMessage({ type: 'saved', failed: ok === false || synced !== true }));
    } else if (m.type === 'input') {
        Module.input.push(...m.events);
    } else if (m.type === 'request') {
        // Files are the Worker's: answered at once, Executor running or not.
        if (m.op.startsWith('aux-')) {
            queueAux(m);
        } else if (m.op === 'insert') {
            insert(m.id, m.arg);
        } else if (m.op === 'eject') {
            ejecting.set(m.id, m.arg);
            Module.requests.push([m.id, 'eject', `/uploads/${m.arg}`]);
        } else if (m.op === 'download') {
            // The image as changed: the original's slices and the changed blocks.
            const o = overlays.find((x) => x.name === m.arg);
            postMessage({ type: 'reply', id: m.id, result: o ? o.blob() : null });
        } else if (m.op === 'stats') {
            const remote = overlays.filter((o) => o.image instanceof RemoteImage);
            postMessage({ type: 'reply', id: m.id, result: { ...Module.stats,
                remoteBytes: remote.reduce((n, o) => n + o.image.fetched, 0),
                remoteRequests: remote.reduce((n, o) => n + o.image.requests, 0),
                cachedChunks: remote.reduce((n, o) => n + o.image.preloaded, 0),    // (this browser's: ChunkCache)
                // blocks not on the server yet (or on their way there)
                unsynced: local || Store.enabled ? overlays.reduce((n, o) => n + o.pending.size, 0) + (Store.round ? 1 : 0) : 0 } });
        } else if (m.op === 'pixels') {
            // The canvas's own pixels (tests: comparing scales needs more
            // than a screenshot's possible browser-side resampling).
            const img = ctx.getImageData(0, 0, canvas.width, canvas.height);
            postMessage({ type: 'reply', id: m.id,
                         result: { width: canvas.width, height: canvas.height, data: img.data } },
                        [img.data.buffer]);
        } else if (m.op === 'list') {
            let names = null;
            try { names = FS.readdir(m.arg).filter((n) => n !== '.' && n !== '..'); } catch { }
            postMessage({ type: 'reply', id: m.id, result: names });
        } else if (m.op === 'read') {
            let text = null;
            try { text = FS.readFile(m.arg, { encoding: 'utf8' }); } catch { }
            postMessage({ type: 'reply', id: m.id, result: text });
        } else if (m.op === 'write') {
            const [path, text] = m.arg;
            FS.writeFile(path, text);
            postMessage({ type: 'reply', id: m.id, result: true });
        } else {
            Module.requests.push([m.id, m.op, m.arg]);
        }
    }
};

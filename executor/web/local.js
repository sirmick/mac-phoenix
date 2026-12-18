// Browser-only saves in the worker. Same XOVL v1 records as host/overlay.h.
// The in-memory Overlay remains the working copy. A flush appends only
// dirty blocks, and a restart ignores the tail after the last commit.
'use strict';

const LocalDisks = (() => {
    const MAGIC = Uint8Array.of(88, 79, 86, 76, 1, 0, 0, 0);
    const HEAD = 12, RECORD = HEAD + OVERLAY_BLOCK;
    let dir;

    async function acquire() {
        if (!navigator.storage?.getDirectory || !navigator.locks)
            throw new Error('Local disks need HTTPS or localhost and writable browser storage.');
        // One local Mac per origin. Terminating the worker releases the lock.
        await new Promise((resolve, reject) => {
            navigator.locks.request('executor-local', { signal: AbortSignal.timeout(1500) }, () => {
                resolve();
                return new Promise(() => {});
            }).catch(() => reject(new Error('Local disks are open in another tab. Close it and retry.')));
        });
        dir = await (await navigator.storage.getDirectory()).getDirectoryHandle('executor-v1', { create: true });
    }

    function header(kind, a, b) {
        const h = new DataView(new ArrayBuffer(HEAD));
        h.setUint32(0, kind, true);
        h.setUint32(4, a, true);
        h.setUint32(8, b, true);
        return new Uint8Array(h.buffer);
    }

    function* records(o, blocks, version) {
        // Bound the temporary copy to 64 records even for a large install.
        const batch = new Uint8Array(Math.min(64, blocks.size ?? 64) * RECORD);
        let at = 0;
        for (const b of blocks) {
            batch.set(header(1, b, version), at);
            batch.set(o.getBlock(b), at + HEAD);
            at += RECORD;
            if (at === batch.length) {
                yield batch;
                at = 0;
            }
        }
        if (at)
            yield batch.subarray(0, at);
    }

    function restore(o, file) {
        const size = file.getSize();
        const read = (at, n) => {
            const bytes = new Uint8Array(n);
            if (file.read(bytes, { at }) !== n)
                throw new Error('Short read from browser storage');
            return bytes;
        };
        const magic = read(0, MAGIC.length);
        if (!MAGIC.every((v, i) => v === magic[i]))
            throw new Error('Invalid local overlay');
        let at = MAGIC.length, end = at, version = 0;
        const pending = new Map();
        while (at + HEAD <= size) {
            const h = new DataView(read(at, HEAD).buffer);
            const kind = h.getUint32(0, true), a = h.getUint32(4, true), b = h.getUint32(8, true);
            at += HEAD;
            if (kind === 1 && a * OVERLAY_BLOCK < o.size && b === version + 1) {
                if (at + OVERLAY_BLOCK > size)
                    break;
                pending.set(a, read(at, OVERLAY_BLOCK));
                at += OVERLAY_BLOCK;
            } else if (kind === 3 && a === version + 1 && b === 0) {
                for (const [block, bytes] of pending)
                    o.putBlock(block, bytes);
                pending.clear();
                version = a;
                end = at;
            } else {
                throw new Error('Invalid local overlay record');
            }
        }
        if (end !== size)
            file.truncate(end);
        return { file, end, version };
    }

    async function open(o, digest, reset) {
        if (!/^[a-f0-9]{64}$/.test(digest))
            throw new Error('Missing disk SHA-256');
        const handle = await dir.getFileHandle(digest + '.overlay', { create: true });
        let file = await handle.createSyncAccessHandle();
        try {
            if (reset || !file.getSize()) {
                file.truncate(0);
                if (file.write(MAGIC, { at: 0 }) !== MAGIC.length)
                    throw new Error('Cannot initialize local disk');
                file.flush();
            }
            let state = restore(o, file);
            // The writable stream replaces its target only on close. Compact
            // before mount, while the machine lock excludes other writers.
            if (state.end > (4 << 20) + 2 * RECORD * o.map.size && handle.createWritable) {
                file.close();
                file = null;
                let out;
                try {
                    out = await handle.createWritable();
                    await out.write(MAGIC);
                    for (const batch of records(o, o.map.keys(), 1))
                        await out.write(batch);
                    await out.write(header(3, 1, 0));
                    await out.close();
                } catch (e) {
                    await out?.abort().catch(() => {});
                    console.warn('Local disk compaction skipped', e);
                }
                file = await handle.createSyncAccessHandle();
                state = restore(o, file);
            }
            o.local = state;
        } catch (e) {
            file?.close();
            throw e;
        }
    }

    function flush(o) {
        if (!o.local || !o.pending.size)
            return;
        const { file, end, version } = o.local;
        let at = end;
        const write = (bytes) => {
            if (file.write(bytes, { at }) !== bytes.length)
                throw new Error('Short write to browser storage');
            at += bytes.length;
        };
        try {
            for (const batch of records(o, o.pending, version + 1))
                write(batch);
            file.flush();
            write(header(3, version + 1, 0));
            file.flush();
        } catch (e) {
            file.truncate(end);
            throw e; // keep pending blocks available for retry and export
        }
        o.local.end = at;
        o.local.version++;
        o.pending.clear();
    }

    return { acquire, open, flush };
})();

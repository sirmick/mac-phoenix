const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const { test } = require('node:test');

test('remote disk cache keeps the size of a chunk evicted during a write', async () => {
    let flush;
    const context = vm.createContext({ setTimeout(fn) { flush = fn; return 1; } });
    const { RemoteImage, ChunkCache } = vm.runInContext(
        fs.readFileSync(require.resolve('../../executor/web/overlay.js'), 'utf8') +
        '\n({ RemoteImage, ChunkCache })', context);
    const disk = new RemoteImage({ size: 4096, remote: { digest: 'disk' } });
    disk.memory.set(0, new Uint8Array(disk.size));
    disk.fresh.add(0);
    disk.used.add(0);
    ChunkCache.put = async () => { disk.memory.delete(0); };
    let size;
    ChunkCache.touch = async (keys, sizes) => { size = sizes.get(disk.cacheKey(0)); };
    disk.keep();
    await flush();
    assert.equal(size, disk.size);
});

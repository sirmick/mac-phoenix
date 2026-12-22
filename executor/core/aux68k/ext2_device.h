#pragma once
#include <ext4.h>
#include <cerrno>
#include <cstdint>

namespace aux68k
{
// lwext4 owns neither the transport nor the mount's lifetime.
template<class Transport>
struct Ext2Device
{
    static constexpr unsigned block = 4096;
    ext4_blockdev_iface iface{};
    ext4_blockdev device{};
    uint8_t scratch[block];
    bool mounted = false;

    bool mount(Transport *io, uint64_t size)
    {
        if (!size || size % block) return false;
        iface.ph_bsize = block;
        iface.ph_bcnt = size / block;
        iface.ph_bbuf = scratch;
        iface.p_user = io;
        iface.open = iface.close = [](ext4_blockdev *) { return 0; };
        iface.bread = [](ext4_blockdev *d, void *p, uint64_t i, uint32_t n) {
            if (i > d->bdif->ph_bcnt || n > d->bdif->ph_bcnt - i || n > SIZE_MAX / block) return EIO;
            return static_cast<Transport *>(d->bdif->p_user)->pread(p, size_t(n) * block, i * block)
                == int64_t(n) * block ? 0 : EIO;
        };
        iface.bwrite = [](ext4_blockdev *d, const void *p, uint64_t i, uint32_t n) {
            if (i > d->bdif->ph_bcnt || n > d->bdif->ph_bcnt - i || n > SIZE_MAX / block) return EIO;
            return static_cast<Transport *>(d->bdif->p_user)->pwrite(p, size_t(n) * block, i * block)
                == int64_t(n) * block ? 0 : EIO;
        };
        device.bdif = &iface;
        device.part_size = size;
        if (ext4_device_register(&device, "aux")) return false;
        if (ext4_mount("aux", "/", false)) { ext4_device_unregister("aux"); return false; }
        mounted = true;
        return true;
    }

    bool unmount()
    {
        if (!mounted) return true;
        mounted = false;
        int err = ext4_umount("/");
        return !ext4_device_unregister("aux") && !err;
    }
};
}

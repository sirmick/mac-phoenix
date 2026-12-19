/* Copyright 1994 - 1998 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

#include <base/common.h>
#include <rsys/process.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <MemoryMgr.h>

#include <quickdraw/cquick.h>
#include <quickdraw/gworld.h>
#include <mman/mman.h>
#include <quickdraw/qcolor.h>
#include <hidpi/hidpi.h>

using namespace Executor;

gw_info_t *gw_info_head, *gw_info_free;

void Executor::ROMlib_InitGWorlds(void)
{
    gw_info_head = nullptr;
    gw_info_free = nullptr;
    /* MacPhoenix: the records live in the application's heap, so each
       process has its own list (Process Manager state). */
    static bool registered;
    if(!registered)
    {
        registered = true;
        ROMlib_process_register_state(&gw_info_head, sizeof gw_info_head);
        ROMlib_process_register_state(&gw_info_free, sizeof gw_info_free);
    }
}

#define LOOKUP_GW_INFO_BY_EXPR(expr, value)   \
    {                                         \
        gw_info_t *t;                         \
                                              \
        for(t = gw_info_head; t; t = t->next) \
        {                                     \
            if(expr == value)                 \
            {                                 \
                return t;                     \
            }                                 \
        }                                     \
        return nullptr;                          \
    }

gw_info_t *
Executor::lookup_gw_info_by_gw(GWorldPtr gw)
{
    LOOKUP_GW_INFO_BY_EXPR(t->gw, gw);
}

gw_info_t *
Executor::lookup_gw_info_by_gw_pixmap(PixMapHandle gw_pixmap)
{
    LOOKUP_GW_INFO_BY_EXPR(t->gw_pixmap, gw_pixmap);
}

gw_info_t *
Executor::lookup_gw_info_by_gw_pixmap_baseaddr(void *baseaddr)
{
    LOOKUP_GW_INFO_BY_EXPR(PIXMAP_BASEADDR(t->gw_pixmap),
                           baseaddr);
}

gw_info_t *
Executor::lookup_gw_info_by_gw_gd_pixmap(PixMapHandle gw_gd_pixmap)
{
    LOOKUP_GW_INFO_BY_EXPR(t->gw_gd_pixmap,
                           gw_gd_pixmap);
}

static void
install_new_gw_info(GWorldPtr graphics_world,
                    GDHandle graphics_world_device,
                    GWorldFlags flags,
                    int gd_allocated_p, bool temp_mem_p)
{
    gw_info_t *new_gw_info;

    if(gw_info_free)
    {
        new_gw_info = gw_info_free;
        gw_info_free = gw_info_free->next;
    }
    else
    {
        new_gw_info = (gw_info_t *)NewPtr(sizeof *new_gw_info);
    }

    new_gw_info->next = gw_info_head;
    gw_info_head = new_gw_info;

    new_gw_info->gw = graphics_world;
    new_gw_info->gw_pixmap = CPORT_PIXMAP(graphics_world);
    new_gw_info->gw_gd = graphics_world_device;
    new_gw_info->gw_gd_pixmap = GD_PMAP(graphics_world_device);
    new_gw_info->flags = flags;
    new_gw_info->pixel_lock_count = 0;
    new_gw_info->gd_allocated_p = gd_allocated_p;
    new_gw_info->temp_mem_p = temp_mem_p;
    new_gw_info->pixels_h = (Handle)PIXMAP_BASEADDR(new_gw_info->gw_pixmap);
}

void delete_gw_info(gw_info_t *gw_info)
{
    gw_info_t *t;

    if(gw_info == gw_info_head)
    {
        gw_info_head = gw_info->next;
    }
    else
    {
        for(t = gw_info_head; t; t = t->next)
        {
            if(t->next == gw_info)
            {
                t->next = t->next->next;
                break;
            }
        }
        if(t == nullptr)
            gui_fatal("gw_info `%p' not in info chain", gw_info);
    }

    gw_info->next = gw_info_free;
    gw_info_free = gw_info;
}

/* MacPhoenix: a GWorld's pixels, in temporary memory with useTempMem as on
   8.6 (the 8.6 Finder's window offscreens, 350K each for a folder window
   at 32 bits: two of them filled its 1 MB partition). MemError says. */
static Handle new_gw_pixels(Size size, GWorldFlags flags)
{
    if(flags & useTempMem)
    {
        GUEST<OSErr> err;
        return TempNewHandle(size, &err);
    }
    return NewHandle(size);
}

/* MacPhoenix: a GWorld's rowBytes as the Mac's NewGWorld makes them: the
   row's bytes plus a long, rounded up to 16 (difftest mman, section
   rowbytes: the same on the Quadra's 7.5.5/7.6.1 and the G3's 8.6, any
   depth, any left edge; 80 -> 96, 640 -> 656). Not measured: what the
   Mac answers when this passes 0x3FFE (the top bits are flags; at 32 bits
   from 4092 pixels wide, Executor's old rounding from 4096); nothing
   checks it here, as before. */
static int gw_row_bytes(int width, int depth)
{
    return ((width * depth + 7) / 8 + 4 + 15) & ~15;
}

QDErr Executor::C_NewGWorld(GUEST<GWorldPtr> *graphics_world_out,
                            INTEGER depth, const Rect *bounds, CTabHandle ctab,
                            GDHandle gw_gd, GWorldFlags flags)
{
    PixMapHandle gw_pixmap, gd_pixmap;
    GWorldPtr graphics_world;
    GUEST<GrafPtr> save_portX;
    int gd_allocated_p = false;

    save_portX = qdGlobals().thePort;

    if(!depth)
    {
        GDHandle max_gd;

        max_gd = GetMaxDevice(bounds);
        if(max_gd == nullptr)
            return paramErr;
        gw_gd = max_gd;
        depth = PIXMAP_PIXEL_SIZE(GD_PMAP(max_gd));

        if(bounds->top || bounds->left)
        {
            Rect *temp_bounds = (Rect *)alloca(sizeof *temp_bounds);

            temp_bounds->bottom = RECT_HEIGHT(bounds);
            temp_bounds->right = RECT_WIDTH(bounds);

            temp_bounds->top = temp_bounds->left = 0;

            bounds = temp_bounds;
        }
    }

    /* tests show that if we allocate the gdevice, then the gdevice's
     baseAddr is the graphics world's locked handle.

     but if the user passes the gdevice in, the pixmap is allocated
     its own handle */

    if(!(flags & noNewDevice))
    {
        Handle gd_pixmap_baseaddr;
        int row_bytes;

        gw_gd = NewGDevice(/* dummy */ 1,
                           /* don't initialize */ -1);
        gd_allocated_p = true;
        /* set the various fields of the newly created graphics
	 device */
        GD_RECT(gw_gd) = *bounds;

        gd_pixmap = GD_PMAP(gw_gd);

        row_bytes = gw_row_bytes(RECT_WIDTH(bounds), depth);
        PIXMAP_SET_ROWBYTES(gd_pixmap, row_bytes);

        gd_pixmap_baseaddr = new_gw_pixels(row_bytes * RECT_HEIGHT(bounds), flags);
        if(!gd_pixmap_baseaddr)
        {
            /* as on 8.6: memFullErr and no GWorld */
            QDErr err = MemError() ? MemError() : memFullErr;
            DisposeGDevice(gw_gd);
            *graphics_world_out = nullptr;
            return err;
        }

        PIXMAP_BASEADDR(gd_pixmap) = (Ptr)gd_pixmap_baseaddr;
        /* MacPhoenix: the device's pixmap keeps the handle (locking the
           GWorld's pixels doesn't change it) and says so, as on 8.6: a
           window opened while this device is current copies it
           (difftest sys gworld.window: Mars Rising). */
        PIXMAP_VERSION(gd_pixmap) = gw_pm_version_handle;

        PIXMAP_BOUNDS(gd_pixmap) = *bounds;
        if(depth > 8)
        {
            PIXMAP_PIXEL_TYPE(gd_pixmap) = RGBDirect;
            PIXMAP_CMP_COUNT(gd_pixmap) = 3;
            switch(depth)
            {
                case 16:
                    PIXMAP_CMP_SIZE(gd_pixmap) = 5;
                    break;
                case 32:
                    PIXMAP_CMP_SIZE(gd_pixmap) = 8;
                    break;
                default:
                    gui_fatal("unknown pixel size");
            }
        }
        else
        {
            PIXMAP_PIXEL_TYPE(gd_pixmap) = 0;
            PIXMAP_CMP_COUNT(gd_pixmap) = 1;
            PIXMAP_CMP_SIZE(gd_pixmap) = depth;
        }
        PIXMAP_PIXEL_SIZE(gd_pixmap) = depth;
        if(ctab == nullptr && depth <= 8)
        {
            int ctab_max_elt = (1 << depth) - 1;

            ctab = PIXMAP_TABLE(gd_pixmap);

            SetHandleSize((Handle)ctab,
                          CTAB_STORAGE_FOR_SIZE(ctab_max_elt));
            CTAB_SIZE(ctab) = ctab_max_elt;
            CTAB_SEED(ctab) = (int32_t)depth;
            CTAB_FLAGS(ctab) = CTAB_GDEVICE_BIT;
            memcpy(CTAB_TABLE(ctab),
                   default_ctab_colors[ROMlib_log2[depth]],
                   sizeof(ColorSpec) << depth);
        }
        else if(ctab && depth <= 8)
        {
            ROMlib_copy_ctab(ctab, PIXMAP_TABLE(gd_pixmap));
        }

        /* #### if color table in the main device matches `ctab', then
	 we should copy the inverse color table from the main device */
        MakeITable(PIXMAP_TABLE(gd_pixmap), GD_ITABLE(gw_gd),
                   GD_RES_PREF(gw_gd));
    }
    else
    {
        if(!gw_gd)
            return paramErr;

        gd_pixmap = GD_PMAP(gw_gd);
        depth = PIXMAP_PIXEL_SIZE(gd_pixmap);
    }

    TheGDeviceGuard guard(gw_gd);
    /* allocate and initialize a new graphics world structure */
    graphics_world = (GWorldPtr)NewPtr(sizeof(GWorld));
    OpenCPort(GW_CPORT(graphics_world));

    gw_pixmap = CPORT_PIXMAP(graphics_world);

    if(!gd_allocated_p)
    {
        Handle gw_pixmap_baseaddr;
        int row_bytes;

        /* #### the `OpenCPort ()' initialization of `gw' sets the
	      default depth of `gw_pixmap' to that of the gworld,
	      which may not match `depth' */
        row_bytes = gw_row_bytes(RECT_WIDTH(bounds), depth);

        PIXMAP_SET_ROWBYTES(gw_pixmap, row_bytes);

        gw_pixmap_baseaddr = new_gw_pixels(row_bytes * RECT_HEIGHT(bounds), flags);
        if(!gw_pixmap_baseaddr)
        {
            /* MacPhoenix: as on 8.6, memFullErr and no GWorld (an empty
               handle for the pixels had the 8.6 Finder draw a folder
               window over its heap) */
            QDErr err = MemError() ? MemError() : memFullErr;
            CloseCPort(GW_CPORT(graphics_world));
            DisposePtr((Ptr)graphics_world);
            qdGlobals().thePort = save_portX;
            *graphics_world_out = nullptr;
            return err;
        }
        PIXMAP_BASEADDR(gw_pixmap)
            = (Ptr)gw_pixmap_baseaddr;
        PIXMAP_VERSION(gw_pixmap) = gw_pm_version_handle;

        PORT_RECT(graphics_world) = PIXMAP_BOUNDS(gw_pixmap) = *bounds;
    }

    /* mark as a GWorld and not a CGrafPort */
    CPORT_VERSION(graphics_world) |= GW_FLAG_BIT;

    install_new_gw_info(graphics_world, gw_gd, 0, gd_allocated_p,
                        (flags & useTempMem) != 0);

    if(flags & pixelsLocked)
        LockPixels(gw_pixmap);

    *graphics_world_out = graphics_world;

    qdGlobals().thePort = save_portX;
    return noErr;
}

bool Executor::ROMlib_lock_handle_base(PixMapHandle pmh, PixMap *pm, handle_base_lock *l)
{
    l->h = nullptr;
    if(!pm || pm->pmVersion != gw_pm_version_handle)
        return false;
    Handle h = (Handle)pm->baseAddr;
    if(!ROMlib_live_handle_p(h) || !*h)
        return false;
    l->pmh = pmh;
    l->pm = pm;
    l->h = h;
    /* a GWorld's pixels: its pixmap's baseAddr is the handle (unlocked)
       or their pointer (locked) */
    gw_info_t *gw = lookup_gw_info_by_gw_pixmap_baseaddr(h);
    if(!gw)
        gw = lookup_gw_info_by_gw_pixmap_baseaddr(*h);
    l->gw_pixmap = gw ? gw->gw_pixmap : nullptr;
    if(l->gw_pixmap)
        LockPixels(l->gw_pixmap);
    else
    {
        l->state = HGetState(h);
        HLock(h);
    }
    (pmh ? (PixMap *)*pmh : pm)->baseAddr = *h;
    return true;
}

void Executor::ROMlib_unlock_handle_base(handle_base_lock *l)
{
    if(!l->h)
        return;
    if(l->gw_pixmap)
        UnlockPixels(l->gw_pixmap);
    else
        HSetState(l->h, l->state);
    (l->pmh ? (PixMap *)*l->pmh : l->pm)->baseAddr = (Ptr)l->h;
    l->h = nullptr;
}

/* MacPhoenix: the pixels handle of a pixmap that isn't a GWorld's and whose
   pmVersion says its baseAddr is a handle; nullptr otherwise */
static Handle handle_baseaddr(PixMapHandle pixels)
{
    if(!pixels || !(PIXMAP_VERSION(pixels) & gw_pm_version_handle))
        return nullptr;
    Handle h = (Handle)PIXMAP_BASEADDR(pixels);
    return ROMlib_live_handle_p(h) && *h ? h : nullptr;
}

Boolean Executor::C_LockPixels(PixMapHandle pixels)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw_pixmap(pixels);
    Handle pixels_baseaddr_h;

    if(gw_info)
    {
        if(gw_info->flags & pixelsLocked)
        {
            gw_info->pixel_lock_count++;
            return true;
        }

        gw_info->flags |= pixelsLocked;
        gui_assert(!gw_info->pixel_lock_count);
        gw_info->pixel_lock_count = 1;

        pixels_baseaddr_h = (Handle)PIXMAP_BASEADDR(pixels);
        /* lock the baseaddr handle memory */
        HSetState(pixels_baseaddr_h, HGetState(pixels_baseaddr_h) | LOCKBIT);
        PIXMAP_BASEADDR(pixels) = *pixels_baseaddr_h;
        PIXMAP_VERSION(pixels) = gw_pm_version_locked;

        HSetState((Handle)pixels, HGetState((Handle)pixels) | LOCKBIT);
    }
    else if(Handle h = handle_baseaddr(pixels))
        /* MacPhoenix: an application's own pixmap over a handle (pmVersion
           says so): the handle is locked, so the pointer GetPixBaseAddr
           gives stays good (EV Nova draws its title through one) */
        HLock(h);

    return true;
}

void Executor::C_UnlockPixels(PixMapHandle pixels)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw_pixmap(pixels);
    Handle pixels_baseaddr_h;
    Ptr pixels_baseaddr;

    if(gw_info)
    {
        if(!(gw_info->flags & pixelsLocked))
        {
            warning_unexpected("attemp to unlock unlocked pixels");
            return;
        }

        gw_info->pixel_lock_count--;
        if(gw_info->flags & pixelsLocked
           && !gw_info->pixel_lock_count)
        {
            gw_info->flags &= ~pixelsLocked;

            pixels_baseaddr = PIXMAP_BASEADDR(pixels);
            pixels_baseaddr_h = gw_info->pixels_h;
            HSetState(pixels_baseaddr_h,
                      HGetState(pixels_baseaddr_h) & ~LOCKBIT);
            PIXMAP_BASEADDR(pixels) = (Ptr)pixels_baseaddr_h;
            PIXMAP_VERSION(pixels) = gw_pm_version_handle;

            HSetState((Handle)pixels, HGetState((Handle)pixels) & ~LOCKBIT);
        }
    }
    else if(Handle h = handle_baseaddr(pixels))
        HUnlock(h);
}

GWorldFlags Executor::C_UpdateGWorld(GUEST<GWorldPtr> *graphics_world,
                                     INTEGER depth, const Rect *bounds,
                                     CTabHandle ctab, GDHandle a_gdevice,
                                     GWorldFlags flags)
{
    gw_info_t *gw_info;
    GWorldPtr gw;
    PixMapHandle gw_pmap;
    CTabHandle gw_pmap_ctab;
    GDHandle gw_gd;
    GDHandle max_gd = nullptr;
    QDErr err;
    GWorldFlags retval = 0;

    gw_info = lookup_gw_info_by_gw(*graphics_world);

    gw = gw_info->gw;
    gw_pmap = gw_info->gw_pixmap;
    gw_gd = gw_info->gw_gd;
    gw_pmap_ctab = PIXMAP_TABLE(gw_pmap);

    if(flags & ~(keepLocal | clipPix | stretchPix | ditherPix))
        return paramErr;

    if(!depth)
    {
        PixMapHandle max_gd_pixmap;

        max_gd = GetMaxDevice(bounds);
        max_gd_pixmap = GD_PMAP(max_gd);

        ctab = PIXMAP_TABLE(max_gd_pixmap);
        depth = PIXMAP_PIXEL_SIZE(GD_PMAP(max_gd));
        gw_gd = max_gd;

        /* #### unclear if this is correct, but it is what `NewGWorld ()'
	 does */
        if(bounds->top || bounds->left)
        {
            Rect *temp_bounds = (Rect *)alloca(sizeof *temp_bounds);

            *temp_bounds = *bounds;
            OffsetRect(temp_bounds,
                       -temp_bounds->left, -temp_bounds->top);
            bounds = temp_bounds;
        }
    }

    if(ctab
       && CTAB_SEED(ctab) != CTAB_SEED(gw_pmap_ctab))
        retval |= mapPix;

    if(depth != PIXMAP_PIXEL_SIZE(gw_pmap))
        retval |= newDepth;

    if(memcmp(bounds, &PIXMAP_BOUNDS(gw_pmap),
              sizeof *bounds))
    {
        if(flags & clipPix)
            retval |= clipPix;
        else if(flags & stretchPix)
            retval |= stretchPix;
        else
            retval |= reallocPix;
    }
    if(retval & (mapPix | newDepth | clipPix | stretchPix | reallocPix))
    {
        GWorldPtr gw_ret;
        GUEST<GWorldPtr> gw_ret_x;
        PixMapHandle gw_pmap_ret;
        gw_info_t *gw_info_ret;
        Rect src_rect, dst_rect;

        /* MacPhoenix: the new pixels where the old ones were */
        err = NewGWorld(&gw_ret_x, depth, bounds, ctab, gw_gd,
                        flags | (gw_info->temp_mem_p ? useTempMem : 0));
        if(err != noErr)
            return err;

        gw_ret = gw_ret_x;
        gw_info_ret = lookup_gw_info_by_gw(gw_ret);
        gw_pmap_ret = CPORT_PIXMAP(gw_ret);

        if(PIXMAP_ROWBYTES(gw_pmap_ret) != PIXMAP_ROWBYTES(gw_pmap))
            retval |= newRowBytes;

        LockPixels(gw_pmap_ret);

        if(flags & (stretchPix | clipPix))
        {
            if(flags & stretchPix)
            {
                src_rect = PIXMAP_BOUNDS(gw_pmap);
                dst_rect = PIXMAP_BOUNDS(gw_pmap_ret);
            }
            else /* if (flags & clipPix) */
            {
                Rect *gw_bounds_ret, *gw_bounds;
                Rect temp_rect;

                gw_bounds_ret = &PIXMAP_BOUNDS(gw_pmap_ret);
                gw_bounds = &PIXMAP_BOUNDS(gw_pmap);

                src_rect = *gw_bounds;
                dst_rect = *gw_bounds_ret;

                OffsetRect(&src_rect,
                           -src_rect.left, -src_rect.top);
                OffsetRect(&dst_rect,
                           -dst_rect.left, -dst_rect.top);

                SectRect(&src_rect, &dst_rect, &temp_rect);
                src_rect = dst_rect = temp_rect;

                OffsetRect(&src_rect,
                           gw_bounds->left, gw_bounds->top);
                OffsetRect(&dst_rect,
                           gw_bounds_ret->left, gw_bounds_ret->top);
            }

            CopyBits(PORT_BITS_FOR_COPY(gw),
                     PORT_BITS_FOR_COPY(gw_ret),
                     &src_rect, &dst_rect,
                     srcCopy, nullptr);
        }
        if(gw_info->flags & pixelsLocked)
        {
            gw_info_ret->flags |= pixelsLocked;
            gw_info_ret->pixel_lock_count = gw_info->pixel_lock_count;
        }
        else
            UnlockPixels(gw_pmap_ret);

        DisposeGWorld(gw);
        *graphics_world = gw_ret_x;
    }

    return retval;
}

void Executor::C_DisposeGWorld(GWorldPtr graphics_world)
{
    gw_info_t *gw_info;

    if((GrafPtr)graphics_world == qdGlobals().thePort)
        qdGlobals().thePort = LM(WMgrPort);

    hidpi::forget_offscreen(graphics_world);
    gw_info = lookup_gw_info_by_gw(graphics_world);

    if(!gw_info)
    {
        warning_unexpected("no gw_info, no deallocation done");
        return;
    }

    /* dispose the fbuf */
    if(gw_info->flags & pixelsLocked)
    {
        Handle h;

        h = gw_info->pixels_h;
        DisposeHandle(h);
    }
    else
        DisposeHandle((Handle)PIXMAP_BASEADDR(gw_info->gw_pixmap));

    if(gw_info->gd_allocated_p)
    {
        // NewPixMap copies the current device’s pixel map. Canvas frees
        // its active preview device between the 32 and 16 pixel icons.
        if(LM(TheGDevice) == gw_info->gw_gd)
            SetGDevice(LM(MainDevice));
        DisposeGDevice(gw_info->gw_gd);
    }

    ClosePort((GrafPtr)graphics_world);
    DisposePtr((Ptr)graphics_world);

    delete_gw_info(gw_info);
}

void Executor::C_GetGWorld(GUEST<CGrafPtr> *port,
                           GUEST<GDHandle> *graphics_device)
{
    *port = theCPort;
    *graphics_device = LM(TheGDevice);
}

void Executor::C_SetGWorld(CGrafPtr port, GDHandle graphics_device)
{
    if(port && GRAPHICS_WORLD_P(port))
    {
        gw_info_t *gw_info;

        gw_info = lookup_gw_info_by_gw((GWorldPtr)port);
        gui_assert(gw_info);

        LM(TheGDevice) = gw_info->gw_gd;
    }
    else
    {
        /* MacPhoenix: a nil device is the main one, whatever the port (nil
           included), as on 8.6 (difftest wind gworld); it was left alone
           unless the port drew on the screen, so after SetGWorld(gw, nil)
           and SetGWorld(nil, nil) the GWorld's device stayed current and
           Mars Rising's window opened on it, drawn off screen. */
        LM(TheGDevice) = graphics_device ? graphics_device : (GDHandle)LM(MainDevice);
    }

    theCPort = port;
}

void Executor::C_AllowPurgePixels(PixMapHandle pixels)
{
    gw_info_t *gw_info;
    Handle pixels_baseaddr_h;

    gw_info = lookup_gw_info_by_gw_pixmap(pixels);
    if(gw_info)
    {
        pixels_baseaddr_h = (Handle)PIXMAP_BASEADDR(pixels);
        if(gw_info->flags & pixelsLocked)
            pixels_baseaddr_h = gw_info->pixels_h;
        HPurge(pixels_baseaddr_h);
        gw_info->flags |= pixelsPurgeable;
    }
}

void Executor::C_NoPurgePixels(PixMapHandle pixels)
{
    gw_info_t *gw_info;
    Handle pixels_baseaddr_h;

    gw_info = lookup_gw_info_by_gw_pixmap(pixels);
    if(gw_info)
    {
        pixels_baseaddr_h = (Handle)PIXMAP_BASEADDR(pixels);
        if(gw_info->flags & pixelsLocked)
            pixels_baseaddr_h = gw_info->pixels_h;
        HNoPurge(pixels_baseaddr_h);
        gw_info->flags &= ~pixelsPurgeable;
    }
}

#define FLAGMASK (pixelsPurgeable | pixelsLocked | keepLocal)

GWorldFlags Executor::C_GetPixelsState(PixMapHandle pixels)
{
    gw_info_t *gw_info;

    gw_info = lookup_gw_info_by_gw_pixmap(pixels);

    return gw_info ? (gw_info->flags & FLAGMASK) : 0;
}

void Executor::C_SetPixelsState(PixMapHandle pixels, GWorldFlags state)
{
    gw_info_t *gw_info;

    if(state & pixelsPurgeable)
        AllowPurgePixels(pixels);
    else
        NoPurgePixels(pixels);

    if(state & pixelsLocked)
        LockPixels(pixels);
    else
        UnlockPixels(pixels);

    gw_info = lookup_gw_info_by_gw_pixmap(pixels);
    if(gw_info)
    {
        if(state & keepLocal)
            gw_info->flags |= keepLocal;
        else
            gw_info->flags &= ~keepLocal;
    }
}

LONGINT Executor::C_GetPixRowBytes(PixMapHandle pm)
{
    return pm ? (*pm)->rowBytes & 0x3FFF : 0; /* the top two bits are flags */
}

Ptr Executor::C_GetPixBaseAddr(PixMapHandle pixels)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw_pixmap(pixels);

    if(gw_info == nullptr)
    {
        gw_info = lookup_gw_info_by_gw_gd_pixmap(pixels);

        /* MacPhoenix: an application's own pixmap whose pmVersion says
           its baseAddr is a handle: the pixels, not the handle (EV Nova
           decoded its title pictures into the master pointers there) */
        if(gw_info == nullptr)
            if(Handle h = handle_baseaddr(pixels))
                return *h;
        if(gw_info == nullptr
           /* don't dereference the screen baseaddr! */
           || gw_info->gw_gd == LM(MainDevice))
            return PIXMAP_BASEADDR(pixels);
        else
            return *(Handle)PIXMAP_BASEADDR(pixels);
    }
    else if(gw_info->flags & pixelsLocked)
        return PIXMAP_BASEADDR(pixels);
    else
        return *(Handle)PIXMAP_BASEADDR(pixels);
}

QDErr Executor::C_NewScreenBuffer(const Rect *global_rect, Boolean purgeable_p,
                                  GUEST<GDHandle> *graphics_device,
                                  GUEST<PixMapHandle> *offscreen_pixmap)
{
    GDHandle max_graphics_device;
    PixMapHandle pixels, gd_pixmap;
    int width, height;
    short rowbytes;
    int bpp;
    GUEST<Ptr> p;

    max_graphics_device = GetMaxDevice(global_rect);
    gd_pixmap = GD_PMAP(max_graphics_device);

    pixels = NewPixMap();
    if(pixels == nullptr)
        return cNoMemErr;

    bpp = PIXMAP_PIXEL_SIZE(gd_pixmap);
    PIXMAP_PIXEL_SIZE(pixels) = PIXMAP_PIXEL_SIZE(gd_pixmap);
    PIXMAP_CMP_COUNT(pixels) = PIXMAP_CMP_COUNT(gd_pixmap);
    PIXMAP_CMP_SIZE(pixels) = PIXMAP_CMP_SIZE(gd_pixmap);

    ROMlib_copy_ctab(PIXMAP_TABLE(gd_pixmap), PIXMAP_TABLE(pixels));

    PIXMAP_BOUNDS(pixels) = *global_rect;
    height = RECT_HEIGHT(global_rect);
    width = RECT_WIDTH(global_rect);

    rowbytes = ((width * bpp + 31) / 32) * 4;

    PIXMAP_SET_ROWBYTES(pixels, rowbytes);

    /* not clear if we should be allocating a ptr or a handle for the
     pixmap baseaddr */
    warning_unexpected("may be incorrectly allocating pointer");

    /* an unlocked pixel map for a graphics world contains a handle to
     the pixel data; not a pointer */
    p = (Ptr)NewPtr(rowbytes * height);

    if(p == nullptr)
    {
        DisposePixMap(pixels);
        return cNoMemErr;
    }

    if(purgeable_p)
        AllowPurgePixels(pixels);
    else
        NoPurgePixels(pixels);
    PIXMAP_BASEADDR(pixels) = p;

    *graphics_device = max_graphics_device;
    *offscreen_pixmap = pixels;
    return noErr;
}

void Executor::C_DisposeScreenBuffer(PixMapHandle pixels)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw_pixmap(pixels);

    /* It's not clear whether we should do more if no gw_info */
    if(gw_info)
    {

        /* dispose of the actual offscreen buffer */
        if(gw_info->flags & pixelsLocked)
        {
            Handle baseaddr;

            baseaddr = gw_info->pixels_h;
            DisposeHandle(baseaddr);
        }
        else
            DisposeHandle((Handle)PIXMAP_BASEADDR(pixels));

        /* and the pixmap */
        DisposePixMap(pixels);
    }
}

GDHandle Executor::C_GetGWorldDevice(GWorldPtr graphics_world)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw(graphics_world);

    return gw_info->gw_gd;
}

Boolean Executor::C_PixMap32Bit(PixMapHandle pixels)
{
    warning_unimplemented("poorly implemented");
    return true;
    /* #warning "Haven't verified that true is better than 0xff or 0 in PixMap32Bit" */
}

PixMapHandle Executor::C_GetGWorldPixMap(GWorldPtr port)
{
    gw_info_t *gw_info = lookup_gw_info_by_gw(port);

    if(gw_info)
        return gw_info->gw_pixmap;
    else
        /* ultima (and others) call `GetGWorldPixMap ()' with a non-gworld
       port */
        return CPORT_PIXMAP(port);
}

QDErr Executor::C_NewTempScreenBuffer(const Rect *global_rect, Boolean purgeable_p,
                                      GUEST<GDHandle> *graphics_device,
                                      GUEST<PixMapHandle> *offscreen_pixmap)
{
    gui_fatal("unimplemented");
#if !defined(LETGCCWAIL)
    return paramErr;
#endif
}

LONGINT Executor::C_OffscreenVersion()
{
    /* #warning OffscreenVersion not properly implemented */
    warning_unimplemented("poorly implemented");
    return 0x130;
}

void Executor::C_GDeviceChanged(GDHandle graphics_device)
{
    /* #warning GDeviceChanged not implemented */
    ROMlib_invalidate_conversion_tables();
    warning_unimplemented("");
}

void Executor::C_PortChanged(GrafPtr port)
{
    /* #warning "PortChanged not implemented; worked around for hypercard" */
    ROMlib_invalidate_conversion_tables();
    warning_unimplemented("");
}

void Executor::C_PixPatChanged(PixPatHandle pixpat)
{
    /* #warning "PixPatChanged not implemented" */
    ROMlib_invalidate_conversion_tables();
    warning_unimplemented("");
}

void Executor::C_CTabChanged(CTabHandle ctab)
{
    /* #warning "CTabChanged not implemented" */
    ROMlib_invalidate_conversion_tables();
    warning_unimplemented("");
}

Boolean Executor::C_QDDone(GrafPtr port)
{
    /* #warning "QDDone not implemented" */
    warning_unimplemented("");
    return true;
}

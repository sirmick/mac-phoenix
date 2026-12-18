#include <rsys/displaymode.h>
#include "executor_host.h"
#include "phoenix.h"
#include "phoenix_sound.h"
#include <sound/sounddriver.h>
#include <guest_watch.h>

#include <base/common.h>
#include <base/traps.h>
#include <mman/mman_private.h>
#include <hfs/hfs.h>
#include <file/file.h>
#include <rsys/hostidle.h>
#include <rsys/process.h>
#include <vdriver/vdriver.h>
#include <rsys/toolevent.h>
#include <error/error.h>
#include <rsys/opentransport.h>
#include <hidpi/hidpi.h>
#include <rsys/ppc_break.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>

int executor_main_entry(int argc, char **argv);

using namespace Executor;

namespace {
std::atomic<int> screenW{640}, screenH{480};
std::atomic<bool> running{false};
std::mutex inputMutex;
bool buttonDown = false;

IEventListener *sink()
{
    return running ? EventSink::instance.get() : nullptr;
}
}

namespace executor_host {

int run(const Config& c)
{
    namespace fs = std::filesystem;

    // Executor's folder settings (fileMisc.cpp InitPaths). Set in-process:
    // setenv() would race getenv() on the host's IPC thread.
    auto& paths = ROMlib_path_overrides;
    paths.clear();
    if(c.direct_system)
        paths["DirectSystem"] = ROMlib_fixed_image;
    Executor::traps::unimplemented_log_path = c.unimplemented_log;
    if(!c.data_dir.empty())
    {
        fs::path d = c.data_dir;
        fs::create_directories(d);
        paths["SystemFolder"] = (d / "System Folder").string();
        paths["Configuration"] = (d / "Configuration").string();
        paths["ExecutorDirectoryMap"] = (d / "cnidmap").string();
        paths["OffsetFile"] = (d / "offset_file").string();
        paths["PrintersIni"] = (d / "printers.ini").string();
        paths["PrintDef"] = (d / "printdef.ini").string();
    }
    std::string vols;
    ROMlib_locked_images.clear();
    for(const auto& cd : c.cdroms)
        ROMlib_locked_images.insert(cd);
    for(const auto& d : c.locked_disks)
        ROMlib_locked_images.insert(d);
    std::vector<std::string> images = c.disks;
    images.insert(images.end(), c.locked_disks.begin(), c.locked_disks.end());
    images.insert(images.end(), c.cdroms.begin(), c.cdroms.end());
    for(const auto& disk : images)
    {
        if(!vols.empty())
            vols += ';';
        vols += disk;
    }
    paths["MacVolumes"] = vols;
    // The data folder is the boot volume, so the System Folder sits at its
    // root as on a real disk; Finder walks whole volumes (Desktop rebuild),
    // so the host root must never be one.
    ROMlib_local_volume_roots.clear();
    ROMlib_local_volume_names.clear();
    if(!c.direct_system && !c.data_dir.empty())
        ROMlib_local_volume_roots.push_back(c.data_dir);
    for(const auto& f : c.shared_folders)
        ROMlib_local_volume_roots.push_back(f);
    // The first shared folder is "Host", as Basilisk's ExtFS names it: the
    // bridge's paths (Host:MacPhoenix:<pid>) and the guest tests use it.
    if(!c.shared_folders.empty())
        ROMlib_local_volume_names[c.shared_folders[0]] = "Host";
    ROMlib_readonly_images = !c.writable_images;
    ROMlib_open_transport = c.open_transport;
    if(!syn68k_select_engine(c.cpu.c_str()))
    {
        fprintf(stderr, "[Executor] unknown 68k core '%s' (mame-68k)\n", c.cpu.c_str());
        return 2;
    }
    ROMlib_heap_death_dialog = false;

    screenW = c.width;
    screenH = c.height;
    PhoenixVideoDriver::cursorX = c.width / 2;
    PhoenixVideoDriver::cursorY = c.height / 2;
    PhoenixVideoDriver::frameHook = c.on_frame;
    hidpi::set_scale(c.scale);
    if(hidpi::active())
        PhoenixVideoDriver::scaledFrameHook = c.on_frame_scaled;
    else if(c.scale > 1.0)
        fprintf(stderr, "[Executor] --executor-scale: built without Skia (-DEXECUTOR_SKIA=ON), 1x\n");
    if(c.on_cursor)
        PhoenixVideoDriver::cursorHook = [f = c.on_cursor](const PhoenixVideoDriver::Cursor &k) {
            f(k.data, k.mask, k.hotX, k.hotY, k.visible);
        };
    if(c.on_audio)
    {
        PhoenixSoundDriver::pushHook = c.on_audio;
        Executor::sound_driver = new PhoenixSoundDriver(); /* sound_init() keeps it */
    }

    // Executor parses its own command line; build one from the config.
    // System heap: 3MB, stack: 256KB, the rest is the application heap.
    int applMB = std::max(4, c.ram_mb - 4);
    std::vector<std::string> args = {
        "mac-phoenix",
        "--size", std::to_string(c.width) + "x" + std::to_string(c.height),
        "--applzone", std::to_string(applMB) + "M",
    };
    if(c.bpp > 0)
    {
        args.push_back("--bpp");
        args.push_back(std::to_string(c.bpp));
    }
    if(c.prefer_ppc)
        args.push_back("--ppc");
    if(c.logtraps)
        args.push_back("--logtraps");
    if(c.logtraps_nesting > 1)
    {
        args.push_back("--logtraps-nesting");
        args.push_back(std::to_string(c.logtraps_nesting));
    }
    if(!c.logtraps_filter.empty())
    {
        args.push_back("--logtraps-filter");
        args.push_back(c.logtraps_filter);
    }
    if(!c.debug_options.empty())
    {
        args.push_back("--debug");
        args.push_back(c.debug_options);
    }
    if(!c.app.empty())
        args.push_back(c.app);

    std::vector<char *> argv;
    for(auto& a : args)
        argv.push_back(a.data());
    argv.push_back(nullptr);

    if(!c.watch.empty())
    {
        uint32_t addr;
        size_t len;
        if(guest_watch_parse(c.watch.c_str(), &addr, &len))
            syn68k_set_watch(addr, len);
        else
            fprintf(stderr, "[watch] bad --watch '%s' (ADDR[:LEN], hex address, 1-16 bytes)\n", c.watch.c_str());
    }
    if(!c.ppc_breaks.empty())
    {
        Executor::ppc_break_arm();
        for(const std::string& spec : c.ppc_breaks)
        {
            std::string err;
            if(spec != "on" && !Executor::ppc_break_add(spec, err))
                fprintf(stderr, "[ppcbreak] %s\n", err.c_str());
        }
    }
    running = true;
    int rc = executor_main_entry((int)args.size(), argv.data());
    running = false;
    return rc;
}

void mouse_moved(int x, int y)
{
    /* the screen's size now (the Display Manager changes it live), the
       configured one until there is a screen */
    int w = screenW.load(), h = screenH.load();
    if(Executor::vdriver && Executor::vdriver->width() > 0)
    {
        w = Executor::vdriver->width();
        h = Executor::vdriver->height();
    }
    x = std::clamp(x, 0, w - 1);
    y = std::clamp(y, 0, h - 1);
    PhoenixVideoDriver::cursorX = x;
    PhoenixVideoDriver::cursorY = y;
    if(auto *s = sink())
        s->mouseMoved(x, y);
}

void mouse_moved_relative(int dx, int dy)
{
    mouse_moved(PhoenixVideoDriver::cursorX + dx, PhoenixVideoDriver::cursorY + dy);
}

void mouse_button(bool down)
{
    std::lock_guard lk(inputMutex);
    if(down == buttonDown)
        return;
    buttonDown = down;
    if(auto *s = sink())
        s->mouseButtonEvent(down, PhoenixVideoDriver::cursorX, PhoenixVideoDriver::cursorY);
}

// All frontends send raw ADB codes. Executor's KeyMap and KeyTranslate
// need the virtual codes normally produced by the ROM keyboard driver.
// In particular, GetKeys in Glider PRO looks for the arrows at $7B–$7E.
static uint8_t adb_to_virtual(uint8_t code)
{
    switch(code)
    {
        case 0x36: return 0x3B;   /* Control */
        case 0x3B: return 0x7B;   /* left arrow */
        case 0x3C: return 0x7C;   /* right arrow */
        case 0x3D: return 0x7D;   /* down arrow */
        case 0x3E: return 0x7E;   /* up arrow */
        case 0x7B: return 0x3C;   /* right Shift */
        case 0x7C: return 0x3D;   /* right Option */
        case 0x7D: return 0x3E;   /* right Control */
        default: return code;
    }
}

void key(bool down, uint8_t adb_code)
{
    if(auto *s = sink())
        s->keyboardEvent(down, adb_to_virtual(adb_code));
}

void wheel(int dh, int dv)
{
    if(sink())
        EventSink::instance->scrollWheel(dh, dv);
}

void get_mouse(int& x, int& y)
{
    x = PhoenixVideoDriver::cursorX;
    y = PhoenixVideoDriver::cursorY;
}

bool app_idle()
{
    return running && ROMlib_app_polled_events.load(std::memory_order_relaxed);
}

std::string current_app_name()
{
    if(!running)
        return {};
    // The front process; CurApName names whichever process runs at this
    // frame (the agent's, while an application quits)
    std::string front = ROMlib_front_process_name();
    if(!front.empty())
    {
        for(char& ch : front)
            if((uint8_t)ch < 0x20 || (uint8_t)ch >= 0x7F)
                ch = '?';
        return front;
    }
    // CurApName ($910): Pascal string, max 31 chars.
    const uint8_t *p = (const uint8_t *)SYN68K_TO_US(0x910);
    if(p[0] > 31)
        return {}; /* not set yet (low memory starts as $FF) */
    int n = p[0];
    std::string name;
    for(int i = 0; i < n; i++)
    {
        uint8_t ch = p[1 + i];
        name += (ch >= 0x20 && ch < 0x7F) ? (char)ch : '?';
    }
    return name;
}

static std::function<void()> poll_hook;

static void call_poll_hook()
{
    if(poll_hook)
        poll_hook();
}

void get_registers(uint32_t d[8], uint32_t a[8])
{
    for(int i = 0; i < 8; i++)
    {
        d[i] = EM_DREG(i);
        a[i] = EM_AREG(i);
    }
}

static std::function<void(const char *)> fatal_hook;

void set_fatal_hook(std::function<void(const char *)> hook)
{
    fatal_hook = std::move(hook);
    if(fatal_hook)
        ROMlib_fatal_hook = [](const char *m) { fatal_hook(m); };
    else
        ROMlib_fatal_hook = nullptr;
}

void set_event_poll_hook(std::function<void()> hook)
{
    poll_hook = std::move(hook);
    ROMlib_event_poll_hook = poll_hook ? call_poll_hook : nullptr;
}

const uint8_t *guest_ram()
{
    return (const uint8_t *)SYN68K_TO_US(0);
}

uint32_t guest_ram_size()
{
    /* ROMlib_memtop is the host address of MemTop. */
    return US_TO_SYN68K(ROMlib_memtop);
}

double cpu_busy()
{
    return Executor::hostidle::busy();
}

bool request_screen_size(int width, int height)
{
    if(!Executor::vdriver || !Executor::ROMlib_dm_size_acceptable(width, height))
        return false;
    Executor::vdriver->requestSize(width, height);
    return true;
}

}  // namespace executor_host

std::string executor_host::ppc_break_command(const std::string& command)
{
    return Executor::ppc_break_command(command);
}

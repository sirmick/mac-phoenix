/*
 *  emulator_config.cpp - Unified emulator configuration implementation
 */

#include "emulator_config.h"
#include "json_utils.h"
#include "bridge_paths.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <unistd.h>
#include <climits>
#include <vector>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace config {

// Helper: Check if file exists
static bool file_exists(const char* path) {
    QFileInfo info{QString::fromLocal8Bit(path)};
    return info.exists() && info.isFile();
}

// Helper: Expand ~ to home directory
static std::string expand_home(const std::string& path) {
    if (path.empty() || path[0] != '~') return path;
    const char* home = getenv("HOME");
    if (!home) return path;
    return std::string(home) + path.substr(1);
}

// Helper: Parse "WIDTHxHEIGHT" string
static bool parse_screen(const std::string& s, uint32_t& w, uint32_t& h) {
    size_t x = s.find('x');
    if (x == std::string::npos) return false;
    try {
        w = static_cast<uint32_t>(std::stoi(s.substr(0, x)));
        h = static_cast<uint32_t>(std::stoi(s.substr(x + 1)));
    } catch (const std::exception&) {
        return false;
    }
    return w > 0 && h > 0;
}

// Helper: a colour depth the 68k video driver publishes (bits)
static bool valid_depth(int d) {
    return d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32;
}

// Helper: Ensure parent directory exists
static void ensure_parent_dir(const std::string& path) {
    size_t slash = path.rfind('/');
    if (slash == std::string::npos) return;
    const QString dir = QString::fromStdString(path.substr(0, slash));
    QDir().mkpath(dir);  // mkpath creates intermediate directories
}

// Remove duplicate paths from a vector, preserving order. Compares by
// realpath() to catch storage_dir-prefixed vs. relative-then-resolved dups.
static void dedup_paths(std::vector<std::string>& paths) {
    std::vector<std::string> seen;
    std::vector<std::string> result;
    for (auto& p : paths) {
        char resolved[PATH_MAX];
        const char* canonical = realpath(p.c_str(), resolved);
        std::string key = canonical ? std::string(canonical) : p;
        bool dup = false;
        for (auto& s : seen) {
            if (s == key) { dup = true; break; }
        }
        if (!dup) {
            seen.push_back(key);
            result.push_back(p);
        }
    }
    if (result.size() != paths.size())
        paths = std::move(result);
}

// Parse a backend token. Returns true on success.
static bool parse_backend(const std::string& s, Backend& out) {
    if (s == "uae")          { out = Backend::UAE;         return true; }
    if (s == "kpx")          { out = Backend::KPX;         return true; }
    if (s == "executor")     { out = Backend::EXECUTOR;    return true; }
    return false;
}

/*
 * Convert config to JSON
 */
QJsonObject EmulatorConfig::to_json() const {
    QJsonObject j;
    auto qstr = [](const std::string& s) { return QString::fromStdString(s); };
    auto str_array = [&](const std::vector<std::string>& v) {
        QJsonArray a;
        for (const auto& s : v) a.append(qstr(s));
        return a;
    };

    // Strip storage_dir prefix to save portable relative paths
    auto strip_roms = [&](const std::string& p) -> std::string {
        std::string prefix = storage_dir + "/roms/";
        if (!storage_dir.empty() && p.substr(0, prefix.size()) == prefix)
            return p.substr(prefix.size());
        return p;
    };
    auto strip_images = [&](const std::vector<std::string>& paths) -> std::vector<std::string> {
        std::string prefix = storage_dir + "/images/";
        std::vector<std::string> out;
        for (auto& p : paths) {
            if (!storage_dir.empty() && p.substr(0, prefix.size()) == prefix)
                out.push_back(p.substr(prefix.size()));
            else
                out.push_back(p);
        }
        return out;
    };

    // CPU
    j["backend"]  = backend_string();
    j["cpu_core"] = qstr(cpu_core);
    j["jit"]      = jit;
    j["idlewait"] = idlewait;

    // UAE JIT internals
    j["jit_fpu"]         = jit_fpu;
    j["jit_debug"]       = jit_debug;
    j["jit_cache_size"]  = jit_cache_size;
    j["jit_lazy_flush"]  = jit_lazy_flush;
    j["jit_inline"]      = jit_inline;
    j["jit_blacklist"]   = qstr(jit_blacklist);

    // Memory & media
    j["ram_mb"]      = (int)ram_mb;
    j["screen"]      = qstr(screen_string());
    j["max_resolution"] = (max_screen_width && max_screen_height)
        ? qstr(std::to_string(max_screen_width) + "x" + std::to_string(max_screen_height))
        : QString();
    j["depth"]       = (int)screen_depth;
    j["audio"]       = audio_enabled;
    j["rom"]         = qstr(strip_roms(rom_path));
    j["disks"]       = str_array(strip_images(disk_paths));
    j["cdroms"]      = str_array(strip_images(cdrom_paths));
    j["extfs"]       = str_array(extfs_paths);
    j["bootdriver"]  = bootdriver;

    // Streaming
    j["codec"]     = qstr(codec);
    j["mousemode"] = qstr(mousemode);

    // Keyboard remap (round-tripped to JS client)
    j["keyboard"] = QJsonObject{
        {"ctrl", qstr(kb_ctrl)},
        {"alt",  qstr(kb_alt)},
        {"meta", qstr(kb_meta)},
        {"fn",   qstr(kb_fn)},
        {"release_on_blur", kb_release_on_blur},
    };

    // Web/server
    j["http_port"]   = http_port;
    j["client_dir"]  = qstr(client_dir);
    j["storage_dir"] = qstr(storage_dir);
    if (!executor_data_dir.empty()) j["executor_data_dir"] = qstr(executor_data_dir);
    if (!executor_app.empty()) j["executor_app"] = qstr(executor_app);
    j["executor_system"] = qstr(executor_system);
    j["executor_start"]  = qstr(executor_start);
    j["executor_fresh"]  = executor_fresh;

    // System
    j["zappram"]                  = zappram;
    if (model_id) j["model_id"]   = model_id;
    j["dismiss_shutdown_dialog"]  = dismiss_shutdown_dialog;
    j["bridge_enabled"]           = bridge_enabled;
    j["browser_enabled"]          = browser_enabled;
#if MACPHOENIX_BROWSER
    j["browser_available"]        = true;   // read-only: built with -DBUILD_BROWSER=ON
#else
    j["browser_available"]        = false;
#endif

    // Network
    j["network"] = qstr(network_string());
    if (!network_if.empty()) j["network_if"] = qstr(network_if);

    // Serial — only emit when set; absence means "disabled".
    if (!serial_a.empty()) j["serial_a"] = qstr(serial_a);
    if (!serial_b.empty()) j["serial_b"] = qstr(serial_b);

    // Logging
    j["log_level"]          = log_level;
    j["debug_connection"]   = debug_connection;
    j["debug_mode_switch"]  = debug_mode_switch;
    j["debug_perf"]         = debug_perf;
    j["debug_network"]      = debug_network;

    // Preserve saved presets from file_config_ (UI-managed)
    if (file_config_.contains("configs") && file_config_.value("configs").isObject()) {
        j["configs"] = file_config_.value("configs");
    }

    return j;
}

/*
 * Merge JSON into config (partial updates OK).
 */
void EmulatorConfig::merge_json(const QJsonObject& j) {
    // ── CPU backend ──────────────────────────────────────────────
    if (j.contains("backend")) {
        std::string b = json_utils::get_string(j, "backend");
        if (!parse_backend(b, backend)) {
            fprintf(stderr, "[Config] Unknown backend '%s', defaulting to 'uae'\n", b.c_str());
            backend = Backend::UAE;
        }
    }

    if (j.contains("cpu_core")) cpu_core = json_utils::get_string(j, "cpu_core");
    if (j.contains("backend") || j.contains("cpu_core")) normalize_cpu_core();

    // ── JIT toggles ──────────────────────────────────────────────
    if (j.contains("jit"))      jit      = json_utils::get_bool(j, "jit");
    // "jit68k" (the Power Mac's DR emulator switch) is gone: it never did
    // anything (docs/cpu/PLAN.md, S15). Old files still carry it; ignored.
    if (j.contains("idlewait")) idlewait = json_utils::get_bool(j, "idlewait");

    // ── UAE JIT internals ───────────────────────────────────────
    if (j.contains("jit_fpu"))        jit_fpu        = json_utils::get_bool(j, "jit_fpu");
    if (j.contains("jit_debug"))      jit_debug      = json_utils::get_bool(j, "jit_debug");
    if (j.contains("jit_cache_size")) jit_cache_size = json_utils::get_int(j, "jit_cache_size");
    if (j.contains("jit_lazy_flush")) jit_lazy_flush = json_utils::get_bool(j, "jit_lazy_flush");
    if (j.contains("jit_inline"))     jit_inline     = json_utils::get_bool(j, "jit_inline");
    if (j.contains("jit_blacklist"))  jit_blacklist  = json_utils::get_string(j, "jit_blacklist");

    // ── Memory & media ──────────────────────────────────────────
    if (j.contains("ram_mb")) ram_mb = json_utils::get_int(j, "ram_mb");
    if (j.contains("screen")) {
        std::string s = json_utils::get_string(j, "screen");
        uint32_t w, h;
        if (parse_screen(s, w, h)) {
            screen_width = w;
            screen_height = h;
        }
    }
    if (j.contains("max_resolution")) {
        std::string s = json_utils::get_string(j, "max_resolution");
        uint32_t w = 0, h = 0;
        if (s.empty() || parse_screen(s, w, h)) {
            max_screen_width = w;
            max_screen_height = h;
        }
    }
    if (j.contains("depth")) {
        // asked for, as --depth is: Executor then starts at it rather than
        // at its System's own depth (the web UI doesn't send "depth" itself)
        int d = json_utils::get_int(j, "depth");
        if (valid_depth(d)) { screen_depth = (uint32_t)d; screen_depth_set = true; }
    }
    if (j.contains("audio")) audio_enabled = json_utils::get_bool(j, "audio");
    if (j.contains("rom")) {
        rom_path = json_utils::get_string(j, "rom");
        if (!rom_path.empty() && rom_path[0] != '/' && !storage_dir.empty())
            rom_path = storage_dir + "/roms/" + rom_path;
    }
    auto resolve_image = [&](std::string& p) {
        if (!p.empty() && p[0] != '/' && !storage_dir.empty())
            p = storage_dir + "/images/" + p;
    };
    if (j.contains("disks")) {
        disk_paths = json_utils::get_string_array(j, "disks");
        for (auto& p : disk_paths) resolve_image(p);
    }
    if (j.contains("cdroms")) {
        cdrom_paths = json_utils::get_string_array(j, "cdroms");
        for (auto& p : cdrom_paths) resolve_image(p);
    }
    if (j.contains("extfs")) {
        QJsonValue ev = j.value("extfs");
        if (ev.isArray()) {
            extfs_paths = json_utils::get_string_array(j, "extfs");
        } else if (ev.isString()) {
            std::string s = json_utils::get_string(j, "extfs");
            if (!s.empty()) extfs_paths = {s};
        }
    }
    if (j.contains("bootdriver")) bootdriver = json_utils::get_int(j, "bootdriver");

    // ── Streaming ───────────────────────────────────────────────
    if (j.contains("codec"))     codec = json_utils::get_string(j, "codec");
    if (j.contains("mousemode")) mousemode = json_utils::get_string(j, "mousemode");

    // ── Keyboard remap ──────────────────────────────────────────
    if (j.value("keyboard").isObject()) {
        QJsonObject kb = j.value("keyboard").toObject();
        if (kb.contains("ctrl")) kb_ctrl = json_utils::get_string(kb, "ctrl");
        if (kb.contains("alt"))  kb_alt  = json_utils::get_string(kb, "alt");
        if (kb.contains("meta")) kb_meta = json_utils::get_string(kb, "meta");
        if (kb.contains("fn"))   kb_fn   = json_utils::get_string(kb, "fn");
        if (kb.contains("release_on_blur"))
            kb_release_on_blur = json_utils::get_bool(kb, "release_on_blur");
    }

    // ── Web/server ──────────────────────────────────────────────
    if (j.contains("http_port"))   http_port = json_utils::get_int(j, "http_port");
    if (j.contains("client_dir"))  client_dir = json_utils::get_string(j, "client_dir");
    if (j.contains("storage_dir")) storage_dir = json_utils::get_string(j, "storage_dir");
    if (j.contains("executor_data_dir")) executor_data_dir = json_utils::get_string(j, "executor_data_dir");
    if (j.contains("executor_app")) executor_app = json_utils::get_string(j, "executor_app");
    if (j.contains("executor_system")) executor_system = json_utils::get_string(j, "executor_system");
    if (j.contains("executor_start")) executor_start = json_utils::get_string(j, "executor_start");
    if (j.contains("executor_fresh")) executor_fresh = json_utils::get_bool(j, "executor_fresh", true);

    // ── System ──────────────────────────────────────────────────
    if (j.contains("zappram")) zappram = json_utils::get_bool(j, "zappram");
    if (j.contains("model_id")) model_id = json_utils::get_int(j, "model_id");
    if (j.contains("dismiss_shutdown_dialog"))
        dismiss_shutdown_dialog = json_utils::get_bool(j, "dismiss_shutdown_dialog");
    if (j.contains("bridge_enabled"))
        bridge_enabled = json_utils::get_bool(j, "bridge_enabled");
    if (j.contains("browser_enabled")) {
        browser_enabled = json_utils::get_bool(j, "browser_enabled");
#if !MACPHOENIX_BROWSER
        if (browser_enabled)
            fprintf(stderr, "[Config] browser_enabled ignored: built without MacBrowser (-DBUILD_BROWSER=ON)\n");
        browser_enabled = false;
#endif
    }

    // ── Network ─────────────────────────────────────────────────
    if (j.contains("network")) {
        std::string n = json_utils::get_string(j, "network");
        if (n == "socket") network = NetworkMode::Socket;
        else network = NetworkMode::None;
    }
    if (j.contains("network_if")) network_if = json_utils::get_string(j, "network_if");

    // ── Serial ──────────────────────────────────────────────────
    // Treat "none" / "off" as explicit disable, mapping to empty string.
    auto normalize_serial = [](std::string s) {
        if (s == "none" || s == "off") return std::string();
        return s;
    };
    if (j.contains("serial_a")) serial_a = normalize_serial(json_utils::get_string(j, "serial_a"));
    if (j.contains("serial_b")) serial_b = normalize_serial(json_utils::get_string(j, "serial_b"));

    // ── Logging ─────────────────────────────────────────────────
    if (j.contains("log_level"))         log_level         = json_utils::get_int(j, "log_level");
    if (j.contains("debug_connection"))  debug_connection  = json_utils::get_bool(j, "debug_connection");
    if (j.contains("debug_mode_switch")) debug_mode_switch = json_utils::get_bool(j, "debug_mode_switch");
    if (j.contains("debug_perf"))        debug_perf        = json_utils::get_bool(j, "debug_perf");
    if (j.contains("debug_network"))     debug_network     = json_utils::get_bool(j, "debug_network");

    // Deduplicate path arrays (config + CLI may specify same path)
    dedup_paths(disk_paths);
    dedup_paths(cdrom_paths);
    dedup_paths(extfs_paths);
}

/*
 * Merge JSON into both runtime config AND file_config_ (for UI/API changes).
 * Only values merged here will be persisted on save().
 */
// The CPU cores each backend runs on (--core). Executor runs on mame-68k
// only (UAE left it, docs/executor/DIRECTION.md W0); the ROM 68k machine
// on either 68k core.
void EmulatorConfig::normalize_cpu_core() {
    const bool ppc = backend == Backend::KPX;
    const bool executor = backend == Backend::EXECUTOR;
    // The vendored Musashi v3.32 was retired (docs/cpu/PLAN.md, C1e): its
    // name means MAME's Musashi now.
    if (cpu_core == "musashi") {
        fprintf(stderr, "[Config] CPU core 'musashi' is retired; using 'mame-68k' (MAME's Musashi)\n");
        cpu_core = "mame-68k";
    }
    const bool fits = ppc ? (cpu_core == "kpx" || cpu_core == "mame-ppc")
                    : executor ? cpu_core == "mame-68k"
                    : (cpu_core == "uae" || cpu_core == "mame-68k");
    if (fits)
        return;
    const char* def = ppc ? "kpx" : executor ? "mame-68k" : "uae";
    // "uae" is the default core, and what older Executor configs say: no
    // message for that.
    if (!cpu_core.empty() && cpu_core != "uae" && cpu_core != "kpx")
        fprintf(stderr, "[Config] CPU core '%s' does not run the %s backend; using '%s'\n",
                cpu_core.c_str(), backend_string(), def);
    cpu_core = def;
}

void EmulatorConfig::merge_ui_json(const QJsonObject& j) {
    merge_json(j);
    for (auto it = j.constBegin(); it != j.constEnd(); ++it) {
        file_config_[it.key()] = it.value();
    }
}

/*
 * Save config to JSON file.
 * Writes file_config_ (UI/file changes only), NOT the full runtime config.
 * CLI-only overrides are never persisted.
 */
bool EmulatorConfig::save() const {
    if (config_path.empty()) {
        fprintf(stderr, "[Config] No config path set, cannot save\n");
        return false;
    }

    try {
        ensure_parent_dir(config_path);

        std::ofstream file(config_path);
        if (!file) {
            fprintf(stderr, "[Config] Failed to open %s for writing\n", config_path.c_str());
            return false;
        }

        file << QJsonDocument(file_config_).toJson(QJsonDocument::Indented).toStdString();
        file.close();
        fprintf(stderr, "[Config] Saved to %s\n", config_path.c_str());
        return true;
    } catch (const std::exception& e) {
        fprintf(stderr, "[Config] Failed to save: %s\n", e.what());
        return false;
    }
}

/*
 * Load from JSON config file
 */
static void load_from_json(EmulatorConfig& config, const char* path) {
    if (!path) return;

    std::string expanded = expand_home(path);
    if (!file_exists(expanded.c_str())) {
        fprintf(stderr, "[Config] No config file at %s, using defaults\n", expanded.c_str());
        return;
    }

    fprintf(stderr, "[Config] Loading: %s\n", expanded.c_str());
    config.config_path = expanded;

    try {
        auto j = json_utils::parse_file(expanded);
        config.file_config_ = j;  // preserve file contents for save()
        config.merge_json(j);
    } catch (const std::exception& e) {
        fprintf(stderr, "[Config] JSON parse error: %s\n", e.what());
    }
}

/*
 * Apply CLI argument overrides
 */
static const char* apply_cli_overrides(EmulatorConfig& config, int& argc, char** argv) {
    const char* rom_path = nullptr;

    for (int i = 1; i < argc; i++) {
        if (!argv[i]) continue;

        // --help / -h
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s [options] [rom-path]\n\n", argv[0]);
            printf("Machine:\n");
            printf("  --rom PATH                 ROM file (or positional arg)\n");
            printf("  --ram MB                   RAM size in megabytes (default: 64)\n");
            printf("  --screen WxH               Display resolution (default: 640x480)\n");
            printf("  --depth N                  68k and Executor: colour depth the screen starts in, bits\n");
            printf("                             (1 2 4 8 16 32; default 32, Executor 32 on 8.x and 8 on 7.x;\n");
            printf("                             8 for 256-colour games)\n");
            printf("  --disk PATH                Disk image (repeatable)\n");
            printf("  --cdrom PATH               CD-ROM image (repeatable)\n");
            printf("  --extfs PATH               Shared folder (repeatable; the ROM machines mount only the first)\n");
            printf("  --bootdriver N             0=any, -62=CD-ROM (default: 0)\n");
            printf("  --storage-dir PATH         Default storage root (default: ~/storage)\n");
            printf("  --executor-data PATH       Executor data dir (default: <storage>/executor)\n");
            printf("  --executor-app PATH        App Executor starts instead of Browser (host path)\n");
            printf("  --executor-system IMAGE    Run on the System Folder of <storage>/images/IMAGE (copied\n");
            printf("                             to <storage>/executor-systems on first use; image mounted too)\n");
            printf("  --executor-start WHAT      finder | browser | path inside the System (default: finder)\n");
            printf("  --[no-]executor-fresh      Start each run from the System's clean copy (default: on)\n");
            printf("  --executor-logtraps        Executor logs every trap call to stderr\n");
            printf("  --executor-debug OPTS      Executor's own debug options, comma-separated: memcheck (heap\n");
            printf("                             consistency checks at every Memory Manager call, slow), allocs\n");
            printf("                             (allocations >= 4K and the code that asked), pcsample (where\n");
            printf("                             PowerPC code spends its time, every 5 s), hidpi (the text\n");
            printf("                             --executor-scale redraws, and what became of it), ppcinterp\n");
            printf("                             (mame-ppc's UML interpreter, not its native back-end), mmu68k\n");
            printf("                             (mame-68k with its PMMU, no tables set up), mmuppc (mame-ppc\n");
            printf("                             translating every access, identity), fslog,\n");
            printf("                             trace, trapfailure, unimplemented, unexpected, errno, sound, all\n");
            printf("  --watch ADDR[:LEN]         Report every write to guest memory ADDR (hex; LEN 1-16, default 4):\n");
            printf("                             old/new value, 68k PC and registers, last traps, host stack (Executor)\n");
            printf("  --executor-ppc-break SPEC  PowerPC breakpoint (Executor; repeatable; docs/executor/PPCTrace.md):\n");
            printf("                             WHERE[@N][*HITS][#MEM], WHERE $ADDR, FRAGMENT[:SECT]+OFF (hex) or\n");
            printf("                             !Routine (Executor's); on a hit registers, back chain, stack, MEM\n");
            printf("                             (rN+OFF:LEN, $ADDR:LEN, ^ reads through), then N instructions traced;\n");
            printf("                             HITS hits reported (default 1, 0 all). \"on\": none yet, for the API\n");
            printf("  --executor-logtraps-nesting N  ... and calls nested N deep in Toolbox callbacks (default 1)\n");
            printf("  --executor-logtraps-filter LIST  ... only calls whose names match these comma-separated\n");
            printf("                             wildcards (\"Gestalt,HideWindow,PB*\"): less slowdown;\n");
            printf("                             -NAME leaves calls out (\"-WaitNextEvent,-Get*\")\n");
            printf("  --executor-writable-images Executor mounts disk images read-write (default: read-only;\n");
            printf("                             not the --executor-system image unless --disk names it too)\n");
            printf("  --[no-]executor-ot         Executor answers Open Transport (default: on)\n");
            printf("  --executor-ppc             Executor runs fat applications' PowerPC code (PowerPC-only\n");
            printf("                             applications always run it; default: off)\n");
            printf("  --executor-scale X         Executor's display scale (2: text drawn from outlines at\n");
            printf("                             twice the size; 1x for programs; needs -DEXECUTOR_SKIA=ON)\n");
            printf("\nCPU:\n");
            printf("  --backend NAME             uae | kpx | executor\n");
            printf("                             (default: uae)\n");
            printf("  --core NAME                CPU core for the backend's architecture:\n");
            printf("                             68k uae | mame-68k (default: uae; musashi = mame-68k)\n");
            printf("                             ppc kpx | mame-ppc (default: kpx)\n");
            printf("  --jit / --no-jit           Enable backend's primary JIT (uae, kpx)\n");
            printf("  --m68k-host N              mame-ppc only: 0 off; 1 host-initiated 68k routines on a\n");
            printf("                             mame-68k core; 2 also A-line traps (experiment, breaks the bridge);\n");
            printf("                             3 all 68k code on mame-68k (C3b, experimental, does not boot yet)\n");
            printf("  --idlewait / --no-idlewait Pause CPU when guest idle (default: on)\n");
            printf("\nMedia:\n");
            printf("  --audio                    Send sound to the browser (default: off; the Mac has sound hardware either way)\n");
            printf("  --audio-dump PATH          Append the audio sent out (raw S16LE 48 kHz stereo) to PATH\n");
            printf("  --zap-pram                 Clear PRAM on startup\n");
            printf("  --model-id N               Machine type reported to the Mac (default: the ROM\n");
            printf("                             machine's; 5 = IIci for Systems before 7.5)\n");
            printf("  --dismiss-shutdown-dialog  Auto-dismiss improper-shutdown dialog\n");
            printf("\nNetworking:\n");
            printf("  --network MODE             none | socket[:PATH] (default: none)\n");
            printf("\nSerial:\n");
            printf("  --serial-a PATH            Port A: 'pty' (auto-allocate),\n");
            printf("                             /dev/pts/N or /dev/ttyUSB0 (open path),\n");
            printf("                             'none'/'off' or omit (disabled)\n");
            printf("  --serial-b PATH            Port B (same syntax as --serial-a)\n");
            printf("\nAutomation:\n");
            printf("  --bridge                   Enable automation bridge\n");
            printf("  --browser                  Run MacBrowser (experimental; needs a -DBUILD_BROWSER=ON build)\n");
            printf("  --headless-http            HTTP API only (no video/audio)\n");
            printf("\nServer:\n");
            printf("  --port N                   HTTP+WS port (default: 11000)\n");
            printf("  --no-webserver             Headless, no HTTP/WebRTC\n");
            printf("  --timeout N                Auto-exit after N seconds\n");
            printf("  --config PATH              JSON config file\n");
            printf("  --screenshots              Dump PPM frames to /tmp\n");
            printf("\nLogging:\n");
            printf("  --log-level N              0–3\n");
            printf("  --debug-connection\n");
            printf("  --debug-mode-switch\n");
            printf("  --debug-perf\n");
            printf("  --debug-network\n");
            printf("  --debug-mame-ppc           mame-ppc: log host ops, exceptions, a per-second CPU sample\n");
            printf("  --quadra-pmmu              Quadra F1ACAD13 with active PMMU (selects mame-68k)\n");
            printf("  --cpu-mmu                  The MMU's cost (docs/executor/Speed.md): mame-68k with its PMMU\n");
            printf("                             (no tables by default), mame-ppc translating every access (identity)\n");
            printf("  --trace-atraps             Record every (A-trap, caller PC); snapshots write atraps.tsv\n");
            printf("  --no-text-feed             Don't patch _StdText (the strings on screen for /api/text)\n");
            printf("  --deterministic            Virtual clock (instruction-counted ticks, fixed date); implies --no-idlewait\n");
            printf("  --snapshot-at NAME@SECS    With --deterministic: snapshot SECS virtual seconds after Finder starts\n");
            printf("  -h, --help                 Show this help message\n");
            exit(0);
        }

        // --config <path> (consumed earlier)
        if (strcmp(argv[i], "--config") == 0 && i+1 < argc) {
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --rom <path>
        if (strcmp(argv[i], "--rom") == 0 && i+1 < argc) {
            config.rom_path = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --disk / --cdrom / --extfs (repeatable)
        if (strcmp(argv[i], "--disk") == 0 && i+1 < argc) {
            config.disk_paths.push_back(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--cdrom") == 0 && i+1 < argc) {
            config.cdrom_paths.push_back(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--extfs") == 0 && i+1 < argc) {
            config.extfs_paths.push_back(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --ram <mb>
        if (strcmp(argv[i], "--ram") == 0 && i+1 < argc) {
            config.ram_mb = static_cast<uint32_t>(atoi(argv[i+1]));
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --bootdriver <refnum>
        if (strcmp(argv[i], "--bootdriver") == 0 && i+1 < argc) {
            config.bootdriver = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --backend <name>
        if (strcmp(argv[i], "--backend") == 0 && i+1 < argc) {
            if (!parse_backend(argv[i+1], config.backend)) {
                fprintf(stderr, "[Config] Unknown backend '%s', defaulting to 'uae'\n", argv[i+1]);
                config.backend = Backend::UAE;
            }
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --jit / --no-jit
        if (strcmp(argv[i], "--jit") == 0) {
            config.jit = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-jit") == 0) {
            config.jit = false; argv[i] = nullptr; continue;
        }

        // --jit68k / --no-jit68k: retired (never did anything); accepted so
        // old command lines and saved launchers keep working.
        if (strcmp(argv[i], "--jit68k") == 0 || strcmp(argv[i], "--no-jit68k") == 0) {
            fprintf(stderr, "[Config] %s is retired and ignored (the DR emulator was never enabled)\n", argv[i]);
            argv[i] = nullptr; continue;
        }

        // --idlewait / --no-idlewait
        if (strcmp(argv[i], "--idlewait") == 0) {
            config.idlewait = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-idlewait") == 0) {
            config.idlewait = false; argv[i] = nullptr; continue;
        }

        // --screen <WxH>
        if (strcmp(argv[i], "--screen") == 0 && i+1 < argc) {
            uint32_t w, h;
            if (parse_screen(argv[i+1], w, h)) {
                config.screen_width = w;
                config.screen_height = h;
            }
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --max-resolution <WxH>  (cap on what's advertised to the guest)
        if (strcmp(argv[i], "--max-resolution") == 0 && i+1 < argc) {
            uint32_t w = 0, h = 0;
            if (parse_screen(argv[i+1], w, h)) {
                config.max_screen_width = w;
                config.max_screen_height = h;
            }
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --depth <bits>  (the starting colour depth: 68k Macs, Executor)
        if (strcmp(argv[i], "--depth") == 0 && i+1 < argc) {
            int d = atoi(argv[i+1]);
            if (valid_depth(d)) { config.screen_depth = (uint32_t)d; config.screen_depth_set = true; }
            else fprintf(stderr, "[Config] --depth %s: not 1, 2, 4, 8, 16 or 32\n", argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --port <n>
        if (strcmp(argv[i], "--port") == 0 && i+1 < argc) {
            config.http_port = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --storage-dir <path>
        if (strcmp(argv[i], "--storage-dir") == 0 && i+1 < argc) {
            config.storage_dir = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        if (strcmp(argv[i], "--executor-logtraps") == 0) {
            config.executor_logtraps = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-logtraps-nesting") == 0 && i + 1 < argc) {
            config.executor_logtraps_nesting = atoi(argv[i + 1]); argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--executor-logtraps-filter") == 0 && i + 1 < argc) {
            config.executor_logtraps_filter = argv[i + 1]; argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--executor-ppc-break") == 0 && i + 1 < argc) {
            config.executor_ppc_break.push_back(argv[i + 1]); argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--watch") == 0 && i + 1 < argc) {
            config.watch = argv[i + 1]; argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--executor-debug") == 0 && i + 1 < argc) {
            config.executor_debug = argv[i + 1]; argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--executor-ot") == 0) {
            config.executor_ot = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-executor-ot") == 0) {
            config.executor_ot = false; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-ppc") == 0) {
            config.executor_ppc = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-scale") == 0 && i + 1 < argc) {
            config.executor_scale = std::clamp(atof(argv[i + 1]), 1.0, 4.0);
            argv[i] = argv[i + 1] = nullptr; i++; continue;
        }
        if (strcmp(argv[i], "--executor-writable-images") == 0) {
            config.executor_writable_images = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-locked-disk") == 0 && i+1 < argc) {
            config.executor_locked_disks.push_back(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        // --core <name> (--executor-cpu: older spelling)
        if ((strcmp(argv[i], "--core") == 0 || strcmp(argv[i], "--executor-cpu") == 0) && i+1 < argc) {
            config.cpu_core = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        // --executor-app <path>
        if (strcmp(argv[i], "--executor-app") == 0 && i+1 < argc) {
            config.executor_app = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-system") == 0 && i+1 < argc) {
            config.executor_system = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-start") == 0 && i+1 < argc) {
            config.executor_start = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--executor-fresh") == 0) {
            config.executor_fresh = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-executor-fresh") == 0) {
            config.executor_fresh = false; argv[i] = nullptr; continue;
        }
        // --executor-data <path>
        if (strcmp(argv[i], "--executor-data") == 0 && i+1 < argc) {
            config.executor_data_dir = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --timeout <sec>
        if (strcmp(argv[i], "--timeout") == 0 && i+1 < argc) {
            config.timeout_seconds = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --screenshots
        if (strcmp(argv[i], "--screenshots") == 0) {
            config.screenshots = true; argv[i] = nullptr; continue;
        }

        // --zap-pram
        if (strcmp(argv[i], "--zap-pram") == 0) {
            config.zappram = true; argv[i] = nullptr; continue;
        }

        // --model-id N
        if (strcmp(argv[i], "--model-id") == 0 && i+1 < argc) {
            config.model_id = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --dismiss-shutdown-dialog / --no-dismiss-shutdown-dialog
        if (strcmp(argv[i], "--dismiss-shutdown-dialog") == 0) {
            config.dismiss_shutdown_dialog = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-dismiss-shutdown-dialog") == 0) {
            config.dismiss_shutdown_dialog = false; argv[i] = nullptr; continue;
        }

        // --no-webserver
        if (strcmp(argv[i], "--no-webserver") == 0) {
            config.enable_webserver = false; argv[i] = nullptr; continue;
        }

        // --audio
        if (strcmp(argv[i], "--audio") == 0) {
            config.audio_enabled = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--audio-dump") == 0 && i + 1 < argc) {
            config.audio_dump_path = argv[i + 1]; argv[i] = argv[i + 1] = nullptr; i++; continue;
        }

        // --headless-http
        if (strcmp(argv[i], "--headless-http") == 0) {
            config.enable_webserver = false;
            config.headless_http = true;
            config.bridge_enabled = true;
            argv[i] = nullptr; continue;
        }

        // --bridge
        if (strcmp(argv[i], "--bridge") == 0) {
            config.bridge_enabled = true; argv[i] = nullptr; continue;
        }

        // --browser
        if (strcmp(argv[i], "--browser") == 0) {
#if MACPHOENIX_BROWSER
            config.browser_enabled = true;
#else
            fprintf(stderr, "[Config] --browser ignored: built without MacBrowser (-DBUILD_BROWSER=ON)\n");
#endif
            argv[i] = nullptr; continue;
        }

        // --ipc (IPC child mode for PPC subprocess)
        if (strcmp(argv[i], "--ipc") == 0) {
            config.ipc_mode = true;
            config.enable_webserver = false;
            argv[i] = nullptr; continue;
        }

        // --serial-a / --serial-b — "none"/"off" disables; anything else
        // is stored as-is (interpreted by serial_unix_init at backend init).
        if (strcmp(argv[i], "--serial-a") == 0 && i+1 < argc) {
            std::string v = argv[i+1];
            config.serial_a = (v == "none" || v == "off") ? std::string() : v;
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--serial-b") == 0 && i+1 < argc) {
            std::string v = argv[i+1];
            config.serial_b = (v == "none" || v == "off") ? std::string() : v;
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --network <mode>[:<path>]
        if (strcmp(argv[i], "--network") == 0 && i+1 < argc) {
            const char* arg = argv[i+1];
            const char* colon = strchr(arg, ':');
            std::string mode_str = colon ? std::string(arg, colon) : std::string(arg);
            if (mode_str == "socket") {
                config.network = NetworkMode::Socket;
                if (colon) config.network_if = colon + 1;
            } else {
                config.network = NetworkMode::None;
            }
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // --log-level <n>
        if (strcmp(argv[i], "--log-level") == 0 && i+1 < argc) {
            config.log_level = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // Debug flags
        if (strcmp(argv[i], "--debug-connection") == 0) {
            config.debug_connection = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--debug-mode-switch") == 0) {
            config.debug_mode_switch = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--snapshot-at") == 0 && i+1 < argc) {
            config.snapshot_at = argv[i+1];
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--deterministic") == 0) {
            config.deterministic = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--trace-atraps") == 0) {
            config.trace_atraps = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--no-text-feed") == 0) {
            config.text_feed = false; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--debug-perf") == 0) {
            config.debug_perf = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--debug-network") == 0) {
            config.debug_network = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--debug-mame-ppc") == 0) {
            config.debug_mame_ppc = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--quadra-pmmu") == 0) {
            config.quadra_pmmu = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--cpu-mmu") == 0) {
            config.cpu_mmu = true; argv[i] = nullptr; continue;
        }
        if (strcmp(argv[i], "--m68k-host") == 0 && i+1 < argc) {
            config.m68k_host = atoi(argv[i+1]);
            argv[i] = nullptr; argv[++i] = nullptr; continue;
        }

        // Positional: ROM path (last non-flag arg)
        if (argv[i][0] != '-') {
            rom_path = argv[i];
            argv[i] = nullptr; continue;
        }

        fprintf(stderr, "[Config] Unknown argument: %s\n", argv[i]);
    }

    // Validate flag combinations
    if (config.quadra_pmmu) {
        if (config.backend != Backend::UAE) {
            fprintf(stderr, "--quadra-pmmu requires the 68k ROM backend\n");
            exit(1);
        }
        config.cpu_core = "mame-68k";
        config.cpu_mmu = true;
    }
    config.normalize_cpu_core();
    // Executor publishes its status (boot phase, current app) only through
    // the IPC child's shared memory, so --headless-http runs it as a
    // subprocess behind the normal web server rather than in-process.
    // It still ends with its guest, as an in-process headless run does.
    if (config.backend == Backend::EXECUTOR && config.headless_http && !config.ipc_mode) {
        config.headless_http = false;
        config.enable_webserver = true;
        config.exit_with_guest = true;
    }

    // --bridge: per-instance ExtFS dir for bridge file I/O. Each
    // mac-phoenix gets its own subfolder under <extfs>/MacPhoenix/
    // keyed by host pid, so two concurrent processes don't fight
    // over the same files. The guest learns the dir through the bridge
    // trap (BRIDGE_DIR, guest_bridge.h); BridgeAgent runs from it.
    if (config.bridge_enabled) {
        std::string root;
        if (config.extfs_paths.empty()) {
            // Scratch under <storage>/tmp (on disk; /tmp may be RAM-backed),
            // removed when this process exits.
            std::string base = config.storage_dir;
            if (base.rfind("~", 0) == 0) {
                const char* home = getenv("HOME");
                base = std::string(home ? home : "") + base.substr(1);
            }
            base += "/tmp";
            QDir().mkpath(QString::fromStdString(base));
            std::string tmpl = base + "/macemu-bridge-XXXXXX";
            std::vector<char> tmp(tmpl.begin(), tmpl.end());
            tmp.push_back('\0');
            if (mkdtemp(tmp.data())) {
                root = tmp.data();
                config.extfs_paths.push_back(root);
                fprintf(stderr, "[Config] Bridge ExtFS: %s\n", root.c_str());
                static std::string created;
                created = root;
                std::atexit([] { QDir(QString::fromStdString(created)).removeRecursively(); });
            }
        } else {
            root = config.extfs_paths[0];
        }
        if (!root.empty()) {
            std::string parent_dir = root + "/MacPhoenix";
            QDir().mkpath(QString::fromStdString(parent_dir));
            /* Parent + IPC child must agree on the same bridge_dir
             * so the BridgeAgent in the guest writes to the same
             * path the parent's /api/* readers poll. Parent
             * publishes its pid via env; child inherits via fork
             * and reuses it. */
            int pid_for_dir = (int)getpid();
            const char* env_pid = getenv("MACPHOENIX_HOST_PID");
            if (env_pid && *env_pid) {
                int v = atoi(env_pid);
                if (v > 0) pid_for_dir = v;
            } else {
                setenv("MACPHOENIX_HOST_PID",
                       std::to_string(pid_for_dir).c_str(), 1);
            }
            config.bridge_dir = parent_dir + "/" +
                                std::to_string(pid_for_dir);
            QDir().mkpath(QString::fromStdString(config.bridge_dir));

            // Remove stale top-level bridge files from the pre-subfolder
            // layout (legacy, when bridge_dir was the extfs root itself).
            for (const char *stale : {
                "bridge_heartbeat", "bridge_loaded", "bridge_step",
                "_bridge_cmd", "_bridge_result", "_bridge_clipboard",
            }) {
                std::string path = root + "/" + stale;
                unlink(path.c_str());
                std::string finf = root + "/.finf/" + stale;
                unlink(finf.c_str());
            }
            fprintf(stderr, "[Config] Bridge dir: %s (under ExtFS)\n",
                    config.bridge_dir.c_str());

            // MacBrowser data dir — sibling to MacPhoenix/<pid>, persistent
            // across PIDs (so bookmarks/downloads survive a restart when the
            // user has an explicit --extfs root). Seed bookmarks.txt with
            // the compiled-in defaults if it doesn't exist; users can edit
            // it on the host with any text editor and the guest reads it
            // via Host:macbrowser:bookmarks.txt.
            if (config.browser_enabled) {
                config.macbrowser_dir = root + "/" + BR_DIR_MACBROWSER;
                std::string dl_dir   = config.macbrowser_dir + "/" + BR_DIR_DOWNLOADS;
                std::string bm_file  = config.macbrowser_dir + "/" + BR_FILE_BOOKMARKS;
                QDir().mkpath(QString::fromStdString(config.macbrowser_dir));
                QDir().mkpath(QString::fromStdString(dl_dir));
                if (access(bm_file.c_str(), F_OK) != 0) {
                    FILE* f = fopen(bm_file.c_str(), "w");
                    if (f) {
                        fprintf(f, "# MacBrowser bookmarks — title<tab>url, one per line.\n");
                        fprintf(f, "# Lines starting with # are ignored.\n");
                        fprintf(f, "# First entry is the home page.\n");
                        fprintf(f, "Google\thttps://www.google.com/\n");
                        fprintf(f, "YouTube test video\thttps://www.youtube.com/watch?v=y0sF5xhGreA\n");
                        fprintf(f, "Macintosh Garden\thttps://macintoshgarden.org/\n");
                        fprintf(f, "mac-phoenix on GitHub\thttps://github.com/sirmick/mac-phoenix\n");
                        fclose(f);
                        fprintf(stderr, "[Config] Seeded %s\n", bm_file.c_str());
                    }
                }
                fprintf(stderr, "[Config] MacBrowser data: %s\n", config.macbrowser_dir.c_str());
            }
        }
    }

    return rom_path;
}

/*
 * Load emulator configuration from all sources
 */
EmulatorConfig load_emulator_config(const char* config_path,
                                      int& argc,
                                      char** argv) {
    EmulatorConfig config;

    // 1. Check for --config override before loading JSON
    const char* config_override = nullptr;
    for (int i = 1; i < argc; i++) {
        if (argv[i] && strcmp(argv[i], "--config") == 0 && i+1 < argc) {
            config_override = argv[i+1];
            break;
        }
    }
    const char* final_path = config_override ? config_override : config_path;

    // 2. Load JSON config (sets values above defaults)
    load_from_json(config, final_path);

    if (final_path && config.config_path.empty()) {
        config.config_path = expand_home(final_path);
    }

    // 3. Apply CLI overrides (highest priority)
    const char* rom_from_cli = apply_cli_overrides(config, argc, argv);

    // 4. Expand ~ in storage_dir (must happen before ROM/disk resolution)
    if (config.storage_dir.empty()) {
        config.storage_dir = "~/storage";
        fprintf(stderr, "[Config] storage_dir not set, defaulting to ~/storage\n");
    }
    config.storage_dir = expand_home(config.storage_dir);

    // 5. Resolve ROM path
    if (rom_from_cli) {
        config.rom_path = rom_from_cli;
    }
    if (!config.rom_path.empty()) {
        config.rom_path = expand_home(config.rom_path);
        if (config.rom_path[0] != '/' && !config.storage_dir.empty()) {
            config.rom_path = config.storage_dir + "/roms/" + config.rom_path;
        }
    }

    // 6. Resolve disk/cdrom paths
    auto resolve_paths = [&](std::vector<std::string>& paths) {
        for (auto& p : paths) {
            p = expand_home(p);
            if (p[0] != '/' && !config.storage_dir.empty()) {
                p = config.storage_dir + "/images/" + p;
            }
        }
    };
    resolve_paths(config.disk_paths);
    resolve_paths(config.cdrom_paths);

    // 7. Deduplicate (config file + CLI may specify same path)
    dedup_paths(config.disk_paths);
    dedup_paths(config.cdrom_paths);
    dedup_paths(config.extfs_paths);

    // 8. Resolve client_dir relative to binary location if it's a relative path.
    //    Searched in order: <exe>/../client (dev tree), <exe>/../share/mac-phoenix/client
    //    (FHS install — /usr/bin/mac-phoenix → /usr/share/mac-phoenix/client).
    if (!config.client_dir.empty() && config.client_dir[0] != '/') {
        char exe_path[4096];
        ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
        if (len > 0) {
            exe_path[len] = '\0';
            char* last_slash = strrchr(exe_path, '/');
            if (last_slash) {
                *last_slash = '\0';
                const std::string exe_dir = exe_path;
                const std::string candidates[] = {
                    exe_dir + "/../" + config.client_dir,
                    exe_dir + "/../share/mac-phoenix/client",
                };
                for (const auto& candidate : candidates) {
                    if (QFileInfo{QString::fromStdString(candidate)}.isDir()) {
                        config.client_dir = candidate;
                        break;
                    }
                }
            }
        }
    }

    return config;
}

/*
 * Print configuration summary
 */
void print_config(const EmulatorConfig& config) {
    fprintf(stderr, "[Config] Backend: %s (arch: %s)\n",
            config.backend_string(), config.arch_string());
    fprintf(stderr, "[Config] RAM: %u MB\n", config.ram_mb);
    if (config.backend == Backend::UAE || config.backend == Backend::KPX) {
        fprintf(stderr, "[Config] JIT: %s\n", config.jit ? "on" : "off");
    }
    fprintf(stderr, "[Config] idlewait: %s\n", config.idlewait ? "on" : "off");
    fprintf(stderr, "[Config] ROM: %s\n",
            config.rom_path.empty() ? "(none)" : config.rom_path.c_str());
    fprintf(stderr, "[Config] Screen: %ux%u\n", config.screen_width, config.screen_height);
    fprintf(stderr, "[Config] Codec: %s, Mouse: %s\n", config.codec.c_str(), config.mousemode.c_str());
    if (config.network != NetworkMode::None) {
        fprintf(stderr, "[Config] Network: %s%s%s\n", config.network_string(),
                config.network_if.empty() ? "" : ":",
                config.network_if.empty() ? "" : config.network_if.c_str());
    }
    if (!config.serial_a.empty() || !config.serial_b.empty()) {
        fprintf(stderr, "[Config] Serial A: %s, Serial B: %s\n",
                config.serial_a.empty() ? "-" : config.serial_a.c_str(),
                config.serial_b.empty() ? "-" : config.serial_b.c_str());
    }
    for (const auto& d : config.disk_paths)
        fprintf(stderr, "[Config] Disk: %s\n", d.c_str());
    for (const auto& c : config.cdrom_paths)
        fprintf(stderr, "[Config] CDROM: %s\n", c.c_str());
    if (config.enable_webserver)
        fprintf(stderr, "[Config] Web server: port %d (signaling WebSocket at /ws on same port)\n",
                config.http_port);
    else
        fprintf(stderr, "[Config] Web server: disabled\n");
    if (config.timeout_seconds > 0)
        fprintf(stderr, "[Config] Timeout: %d seconds\n", config.timeout_seconds);
    if (config.screenshots)
        fprintf(stderr, "[Config] Screenshots: enabled\n");
    if (config.log_level > 0)
        fprintf(stderr, "[Config] Log level: %d\n", config.log_level);
}

}  // namespace config

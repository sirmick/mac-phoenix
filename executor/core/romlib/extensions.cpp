/* MacPhoenix: run the System Folder's extensions at startup.
 *
 * 7.5.5's loader (System 'lmgr' 0) goes through Extensions, Control Panels
 * and the System Folder itself in name order, and for every file of type
 * INIT, cdev, RDEV or fext opens its resource fork, grows the System heap by the
 * file's 'sysz' request, and calls each 'INIT' resource with the file as
 * the current resource file; then it closes the file (an INIT that wants
 * to stay keeps its code with DetachResource).
 *
 * Here only the files on the allow list run: res/extension-policy.txt
 * (embedded), replaced by <data_dir>/extension-policy.txt when that file
 * exists. tools/macdecode/inits.yaml says which extensions need what.
 */
#include <base/common.h>
#include <base/trapglue.h>
#include <FileMgr.h>
#include <AliasMgr.h>
#include <MemoryMgr.h>
#include <ResourceMgr.h>
#include <OSUtil.h>
#include <Gestalt.h>
#include <Package.h>
#include <file/file.h>
#include <mman/mman.h>
#include <rsys/extensions.h>
#include <rsys/helppkg.h>
#include <rsys/drag.h>
#include <rsys/stdfilepkg.h>
#include <SegmentLdr.h>
#include <rsys/component.h>
#include <sound/sounddriver.h>
#include <rsys/quicktime.h>
#include <rsys/gestalt.h>
#include <rsys/version.h>
#include <prefs/prefs.h>
#include <util/macstrings.h>

#include <cmrc/cmrc.hpp>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

CMRC_DECLARE(resources);

using namespace Executor;

namespace
{
std::set<std::string> load_allow_list()
{
    std::set<std::string> allow;
    std::string override_path = (fs::path(ROMlib_system_folder_path()).parent_path()
                                 / "extension-policy.txt").string();
    std::string text;
    std::ifstream user(override_path);
    if(user)
    {
        std::stringstream ss;
        ss << user.rdbuf();
        text = ss.str();
        fprintf(stderr, "[Executor] extension policy: %s\n", override_path.c_str());
    }
    else
    {
        auto efs = cmrc::resources::get_filesystem();
        auto f = efs.open("extension-policy.txt");
        text.assign(f.begin(), f.end());
    }
    std::istringstream in(text);
    std::string line;
    while(std::getline(in, line))
    {
        auto hash = line.find('#');
        if(hash != std::string::npos)
            line.resize(hash);
        while(!line.empty() && isspace((unsigned char)line.back()))
            line.pop_back();
        size_t start = 0;
        while(start < line.size() && isspace((unsigned char)line[start]))
            start++;
        if(start >= line.size())
            continue;
        line = line.substr(start);
        /* "NAME @ 7.6": only on that System or a later one */
        auto at = line.find(" @ ");
        if(at != std::string::npos)
        {
            unsigned major = 0, minor = 0;
            sscanf(line.c_str() + at + 3, "%u.%u", &major, &minor);
            line.resize(at);
            while(!line.empty() && isspace((unsigned char)line.back()))
                line.pop_back();
            if((uint16_t)LM(SysVersion) < ((major << 8) | (minor << 4)))
                continue;
        }
        allow.insert(line);
    }
    return allow;
}

/* Is a file listed? Names are compared without leading and trailing
   spaces, as the list is read: " CFM-68K Runtime Enabler" begins with one
   so that it loads first. */
bool listed(const std::set<std::string> &allow, const std::string &name)
{
    size_t start = name.find_first_not_of(' ');
    if(start == std::string::npos)
        return false;
    size_t end = name.find_last_not_of(' ');
    return allow.count(name.substr(start, end - start + 1)) != 0;
}

/* "-NAME": never used, whatever the file runs at startup (the Monitors
   control panels, which can't change Executor's screen): kept in the set
   with its '-'. */
bool denied(const std::set<std::string> &allow, const std::string &name)
{
    return listed(allow, "-" + name.substr(std::min(name.find_first_not_of(' '), name.size())));
}

struct Item
{
    Str63 name;
    OSType type;
    LONGINT catalogID;
};

/* The files of one folder, in the order the loader visits them. */
std::vector<Item> folder_files(INTEGER vref, LONGINT dirid)
{
    std::vector<Item> out;
    for(INTEGER i = 1;; i++)
    {
        CInfoPBRec pb = {};
        Str63 name;
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = vref;
        pb.hFileInfo.ioDirID = dirid;
        pb.hFileInfo.ioFDirIndex = i;
        if(PBGetCatInfo(&pb, false) != noErr)
            break;
        if(pb.hFileInfo.ioFlAttrib & 0x10) /* a directory */
            continue;
        Item it;
        memcpy(it.name, name, name[0] + 1);  /* a host copy, for sorting */
        it.type = pb.hFileInfo.ioFlFndrInfo.fdType;
        it.catalogID = pb.hFileInfo.ioDirID;
        out.push_back(it);
    }
    /* HFS keeps a directory sorted (case- and diacritical-insensitively);
       a host directory doesn't. */
    std::sort(out.begin(), out.end(), [](const Item &a, const Item &b) {
        return RelString(a.name, b.name, false, false) < 0;
    });
    return out;
}

/* A Mac Roman name as UTF-8, as the allow list is written. */
std::string to_string(ConstStringPtr p)
{
    std::string out;
    for(char32_t c : toUnicode(mac_string_view(p)))
    {
        if(c < 0x80)
            out += (char)c;
        else if(c < 0x800)
            out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 0x3F));
        else
            out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 0x3F)),
                out += (char)(0x80 | (c & 0x3F));
    }
    return out;
}

/* Call one INIT: its code, as the loader does (JSR with A0 holding the
   INIT's handle: Control Strip detaches the handle it is given there to
   keep its patches, and on a real boot its code stays as a locked handle
   outside the resource map). An 'AINI' gets D0 = 0 as well, HLock's
   result in the loader, which the ASLM Loader takes for its install
   message. */
void call_init(Handle h, bool aini = false)
{
    HLock(h);
    LONGINT d[8], a[7];
    for(int i = 0; i < 8; i++)
        d[i] = EM_DREG(i);
    for(int i = 0; i < 7; i++)
        a[i] = EM_AREG(i);
    if(aini)
        EM_D0 = 0;
    EM_A0 = ptr_to_longint(h);
    // Attribute trap changes to the INIT/AINI logged just above this call.
    // Compare guest pointers only within a run. Report stable trap numbers.
    static const bool trace = std::getenv("EXECUTOR_BOOT_TRACE") != nullptr;
    std::vector<TrapTableEntry> before;
    if(trace)
    {
        before.reserve(NOSENTRIES + NTOOLENTRIES);
        before.insert(before.end(), ostraptable, ostraptable + NOSENTRIES);
        before.insert(before.end(), tooltraptable, tooltraptable + NTOOLENTRIES);
    }
    execute68K(US_TO_SYN68K(*h));
    if(trace)
    {
        for(int i = 0; i < NOSENTRIES; ++i)
            if(before[i].raw != ostraptable[i].raw)
                fprintf(stderr, "[boot] trap OS %02x\n", i);
        for(int i = 0; i < NTOOLENTRIES; ++i)
            if(before[NOSENTRIES + i].raw != tooltraptable[i].raw)
                fprintf(stderr, "[boot] trap Toolbox %03x\n", i);
    }
    for(int i = 0; i < 8; i++)
        EM_DREG(i) = d[i];
    for(int i = 0; i < 7; i++)
        EM_AREG(i) = a[i];
}

void run_file(INTEGER vref, LONGINT dirid, const Item &it)
{
    /* In the System heap, as the loader runs them: an INIT's code and
       what it allocates stay after its file closes, and NewGestalt takes
       selector functions from the System heap only. */
    TheZoneGuard guard(LM(SysZone));

    /* Guest code sees the name: on this (low) stack, not the host heap. */
    Str63 name;
    memcpy(name, it.name, it.name[0] + 1);
    INTEGER rn = HOpenResFile(vref, dirid, name, fsRdPerm);
    if(rn == -1)
    {
        fprintf(stderr, "[Executor] extension %s: can't open (%d)\n",
                to_string(it.name).c_str(), (int)LM(ResErr));
        return;
    }
    INTEGER saved = CurResFile();
    UseResFile(rn);

    if(Handle sysz = Get1Resource("sysz"_4, 0))
    {
        int32_t want = *(GUEST<int32_t> *)*sysz;
        int32_t have = FreeMemSys();
        if(have < want)
        {
            /* The loader grows the System heap by what the request lacks. */
            ROMlib_grow_syszone(want - have);
            if(FreeMemSys() < want)
                fprintf(stderr, "[Executor] extension %s: asks %d bytes of System heap, %d free\n",
                        to_string(it.name).c_str(), want, FreeMemSys());
        }
    }

    /* 'INIT' resources by ID. */
    std::vector<INTEGER> ids;
    INTEGER n = Count1Resources("INIT"_4);
    for(INTEGER i = 1; i <= n; i++)
        if(Handle h = Get1IndResource("INIT"_4, i))
        {
            GUEST<INTEGER> id;
            GUEST<ResType> type;
            Str255 rname;
            GetResInfo(h, &id, &type, rname);
            ids.push_back(id);
        }
    std::sort(ids.begin(), ids.end());
    for(INTEGER id : ids)
    {
        UseResFile(rn);
        Handle h = Get1Resource("INIT"_4, id);
        if(!h || !*h)
            continue;
        fprintf(stderr, "[Executor] extension %s: INIT %d\n", to_string(it.name).c_str(), id);
        call_init(h);
    }

    UseResFile(saved);
    CloseResFile(rn);
}

/* 'AINI' resources, which 7.5.5's loader runs before any INIT ('lmgr' 0):
   the System file's, then those of the files of type 'AINI' in Extensions
   and of the control panels in Control Panels. Each list in ID order;
   the negative IDs of both lists first, the loader's own set-up, then the
   rest. 29500 never runs. The System's are ASLM Loader (-32700, starts
   the Shared Library Manager), ROM Ether (30), Flagship (30000) and
   Responder (32000); they run when the allow list names them as "System
   AINI <id>". A file's run when the file is allowed. */
struct Aini
{
    INTEGER id;
    INTEGER vref; /* 0 for the System file */
    LONGINT dirid;
    Str63 name;
};

std::vector<INTEGER> aini_ids(INTEGER rn)
{
    std::vector<INTEGER> ids;
    INTEGER saved = CurResFile();
    UseResFile(rn);
    INTEGER n = Count1Resources("AINI"_4);
    for(INTEGER i = 1; i <= n; i++)
    {
        SetResLoad(false);
        Handle h = Get1IndResource("AINI"_4, i);
        SetResLoad(true);
        if(h)
        {
            GUEST<INTEGER> id;
            GUEST<ResType> type;
            Str255 rname;
            GetResInfo(h, &id, &type, rname);
            ids.push_back(id);
        }
    }
    UseResFile(saved);
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::vector<Aini> collect_ainis(OSType folder, OSType file_type, const std::set<std::string> &allow)
{
    std::vector<Aini> out;
    if(file_type == "AINI"_4)
        for(INTEGER id : aini_ids(LM(SysMap)))
            if(allow.count("System AINI " + std::to_string(id)))
                out.push_back({ id, 0, 0, { 0 } });
    GUEST<INTEGER> vref_g;
    GUEST<LONGINT> dirid_g;
    if(FindFolder(-32768 /* kOnSystemDisk */, folder, false, &vref_g, &dirid_g) != noErr)
        return out;
    for(const Item &it : folder_files(vref_g, dirid_g))
    {
        if(it.type != file_type || !listed(allow, to_string(it.name)))
            continue;
        Str63 name;
        memcpy(name, it.name, it.name[0] + 1);
        INTEGER rn = HOpenResFile(vref_g, dirid_g, name, fsRdPerm);
        if(rn == -1)
            continue;
        for(INTEGER id : aini_ids(rn))
        {
            Aini a = { id, vref_g, dirid_g, { 0 } };
            memcpy(a.name, it.name, it.name[0] + 1);
            out.push_back(a);
        }
        CloseResFile(rn);
    }
    std::stable_sort(out.begin(), out.end(), [](const Aini &a, const Aini &b) { return a.id < b.id; });
    return out;
}

void run_ainis(const std::vector<Aini> &list, INTEGER lo, INTEGER hi)
{
    TheZoneGuard guard(LM(SysZone));
    for(const Aini &a : list)
    {
        if(a.id < lo || a.id > hi || a.id == 29500)
            continue;
        INTEGER saved = CurResFile();
        INTEGER rn = -1;
        if(a.vref)
        {
            Str63 name;
            memcpy(name, a.name, a.name[0] + 1);
            rn = HOpenResFile(a.vref, a.dirid, name, fsRdPerm);
            if(rn == -1)
                continue;
        }
        UseResFile(a.vref ? rn : (INTEGER)LM(SysMap));
        Handle h = Get1Resource("AINI"_4, a.id);
        if(h && *h)
        {
            fprintf(stderr, "[Executor] extension %s: AINI %d\n",
                    a.vref ? to_string(a.name).c_str() : "System", a.id);
            call_init(h, true);
        }
        UseResFile(saved);
        if(rn != -1)
            CloseResFile(rn);
    }
}
}

namespace
{
/* Code that runs at startup: the loader's INITs and AINIs, Finder's
   extensions (fext) and background applications (appe). A cdev counts
   when it has INIT or AINI resources; a plain control panel stays where it
   is. */
bool runs_at_startup(INTEGER vref, LONGINT dirid, const Item &it)
{
    if(it.type == "INIT"_4 || it.type == "RDEV"_4 || it.type == "fext"_4 || it.type == "appe"_4
       || it.type == "AINI"_4)
        return true;
    if(it.type != "cdev"_4)
        return false;
    Str63 name;
    memcpy(name, it.name, it.name[0] + 1);
    INTEGER saved = CurResFile();
    INTEGER rn = HOpenResFile(vref, dirid, name, fsRdPerm);
    if(rn == -1)
        return false;
    UseResFile(rn);
    bool inits = Count1Resources("INIT"_4) > 0 || Count1Resources("AINI"_4) > 0;
    UseResFile(saved);
    CloseResFile(rn);
    return inits;
}

/* A sub-folder of the System Folder, made if asked; 0 if none. */
LONGINT sub_folder(INTEGER vref, LONGINT sysdir, const char *cname, bool create)
{
    Str63 name;
    name[0] = strlen(cname);
    memcpy(name + 1, cname, name[0]);
    CInfoPBRec pb = {};
    pb.hFileInfo.ioNamePtr = name;
    pb.hFileInfo.ioVRefNum = vref;
    pb.hFileInfo.ioDirID = sysdir;
    if(PBGetCatInfo(&pb, false) == noErr && (pb.hFileInfo.ioFlAttrib & 0x10))
        return pb.dirInfo.ioDrDirID;
    if(!create)
        return 0;
    HParamBlockRec hpb = {};
    hpb.fileParam.ioNamePtr = name;
    hpb.fileParam.ioVRefNum = vref;
    hpb.fileParam.ioDirID = sysdir;
    if(PBDirCreate(&hpb, false) != noErr)
        return 0;
    return hpb.fileParam.ioDirID;
}

void move(INTEGER vref, LONGINT from, const Item &it, LONGINT to, const char *where)
{
    Str63 name;
    memcpy(name, it.name, it.name[0] + 1);
    CMovePBRec pb = {};
    pb.ioNamePtr = name;
    pb.ioVRefNum = vref;
    pb.ioDirID = from;
    pb.ioNewName = nullptr;
    pb.ioNewDirID = to;
    OSErr err = PBCatMove(&pb, false);
    fprintf(stderr, "[Executor] extension %s: %s%s\n", to_string(it.name).c_str(), where,
            err == noErr ? "" : " (failed)");
}
}

/* As Extensions Manager does: what isn't allowed waits in "<folder>
   (Disabled)", where neither the loader nor the Finder looks; what is
   allowed comes back. What the policy denies ("-NAME") goes there too, a
   control panel that runs nothing at startup or a Control Strip module
   (into "Control Strip (Disabled)") included, and stays there. */
static void sort_out_disabled(const std::set<std::string> &allow)
{
    GUEST<INTEGER> vref_g;
    GUEST<LONGINT> sysdir_g;
    if(FindFolder(-32768 /* kOnSystemDisk */, "macs"_4, false, &vref_g, &sysdir_g) != noErr)
        return;
    INTEGER vref = vref_g;
    LONGINT sysdir = sysdir_g;
    struct Pair
    {
        const char *active, *disabled;
    };
    for(Pair p : { Pair { "Extensions", "Extensions (Disabled)" },
                   Pair { "Control Panels", "Control Panels (Disabled)" },
                   /* (HFS: 31 characters at most) */
                   Pair { "Control Strip Modules", "Control Strip (Disabled)" },
                   Pair { nullptr, "System Extensions (Disabled)" } })
    {
        LONGINT active = p.active ? sub_folder(vref, sysdir, p.active, false) : sysdir;
        if(!active)
            continue;
        LONGINT disabled = sub_folder(vref, sysdir, p.disabled, false);
        for(const Item &it : folder_files(vref, active))
            if(inactive_extensions.count(it.catalogID) || denied(allow, to_string(it.name))
               || (!listed(allow, to_string(it.name)) && runs_at_startup(vref, active, it)))
            {
                if(!disabled)
                    disabled = sub_folder(vref, sysdir, p.disabled, true);
                if(disabled)
                    move(vref, active, it, disabled, "disabled");
            }
        if(disabled)
            for(const Item &it : folder_files(vref, disabled))
                if(!inactive_extensions.count(it.catalogID) && listed(allow, to_string(it.name)))
                    move(vref, disabled, it, active, "enabled");
    }
}

/* The components of the files of type 'thng' in Extensions, which the
   System registers itself after the extensions have run (7.5.5: 'gpch'
   667). Registering runs no code unless a component asks for its
   register message. */
static void register_component_files()
{
    GUEST<INTEGER> vref;
    GUEST<LONGINT> dirid;
    if(FindFolder(-32768 /* kOnSystemDisk */, "extn"_4, false, &vref, &dirid) != noErr)
        return;
    for(const Item &it : folder_files(vref, dirid))
    {
        if(it.type != "thng"_4)
            continue;
        Str63 name;
        memcpy(name, it.name, it.name[0] + 1);
        INTEGER rn = HOpenResFile(vref, dirid, name, fsRdPerm);
        if(rn == -1)
            continue;
        int32_t n = ROMlib_register_components(rn, true);
        fprintf(stderr, "[Executor] components: %s registered %d\n", to_string(it.name).c_str(), n);
        CloseResFile(rn);
    }
}

/* MacPhoenix: QuickTime's components without QuickTime's INIT
   (docs/executor/QuickTime.md, route B): the codecs, handlers and the
   music synthesizer of the QuickTime files on the System disk, in
   Extensions or where the policy put them, registered as
   RegisterComponentResourceFile would. The INIT stays off; Executor
   answers the calls around them. A file the policy lets run registers
   its own. */
static struct
{
    bool found = false;
    INTEGER vref = 0;
    LONGINT dirid = 0;
    Str63 name;
} quicktime_file;

bool Executor::ROMlib_quicktime_file(INTEGER *vref, LONGINT *dirid, Str63 name)
{
    if(!quicktime_file.found)
        return false;
    *vref = quicktime_file.vref;
    *dirid = quicktime_file.dirid;
    memcpy(name, quicktime_file.name, quicktime_file.name[0] + 1);
    return true;
}

static void register_quicktime_files(const std::set<std::string> &allow)
{
    GUEST<INTEGER> vref_g;
    GUEST<LONGINT> sysdir_g;
    if(FindFolder(-32768 /* kOnSystemDisk */, "macs"_4, false, &vref_g, &sysdir_g) != noErr)
        return;
    INTEGER vref = vref_g;
    gestalt_set_quicktime_version(0x02508000);
    for(const char *folder : { "Extensions", "Extensions (Disabled)" })
    {
        LONGINT dirid = sub_folder(vref, sysdir_g, folder, false);
        if(!dirid)
            continue;
        for(const Item &it : folder_files(vref, dirid))
        {
            std::string name = to_string(it.name);
            if(name != "QuickTime™" && name != "QuickTime™ PowerPlug"
               && name != "QuickTime™ Musical Instruments")
                continue;
            if(listed(allow, name) && !denied(allow, name))
                continue;
            /* PowerPlug's are PowerPC code a 68k Mac never loads; on a
               PowerPC Mac they are native codecs QuickTime™ has 68k ones
               of (one each in a G3's lists), which call back through
               QuickTimeLib routines Executor doesn't export
               (ImageCodecBusy, the remap tables) and
               CallComponentFunctionWithStorageProcInfo: left out, Apple's
               68k codecs decode through Mixed Mode */
            if(name == "QuickTime™ PowerPlug")
                continue;
            /* a component file in Extensions: register_component_files's */
            if(it.type == "thng"_4 && !strcmp(folder, "Extensions"))
                continue;
            Str63 pname;
            memcpy(pname, it.name, it.name[0] + 1);
            INTEGER rn;
            {
                TheZoneGuard guard(LM(SysZone));
                rn = HOpenResFile(vref, dirid, pname, fsRdPerm);
            }
            if(rn == -1)
                continue;
            int32_t n = ROMlib_register_components(rn, true, true);
            fprintf(stderr, "[Executor] components: %s registered %d (without its INIT)\n", name.c_str(), n);
            /* Gestalt 'qtim': the version of the QuickTime whose
               components these are, its 'vers' 1 (3.0.2 on 8.6, as the G3
               answers; EV Nova wants 3.0) */
            if(name == "QuickTime™" && n > 0)
            {
                quicktime_file.found = true;
                quicktime_file.vref = vref;
                quicktime_file.dirid = dirid;
                memcpy(quicktime_file.name, pname, pname[0] + 1);
                INTEGER saved = CurResFile();
                UseResFile(rn);
                if(Handle v = Get1Resource("vers"_4, 1))
                    if(GetHandleSize(v) >= 4)
                        gestalt_set_quicktime_version(READUL(ptr_to_longint(*v)));
                UseResFile(saved);
            }
            CloseResFile(rn);
        }
    }
}

/* What InitAllPacks leaves: AppPacks holding the System file's PACK 0-7.
   The packages themselves run in C++ (the Pack traps never call these),
   but code checks the handles: Date & Time's clock draws nothing unless
   AppPacks[6] is a resource that starts with the 'PACK' header.  Every
   launch clears AppPacks (InitPerProcessLowMem), so it runs again then. */
void Executor::ROMlib_install_app_packs()
{
    if(!ROMlib_apple_system_file || !LM(SysMapHndl))
        return;
    /* The packages the Quadra ROM holds (4, 5, 7: SANE and Binary-Decimal)
       are not in the System file; a real boot's slots point into ROM. A
       stand-in with Apple's header (BRA.S; 'PACK'; id; version) whose code
       is the package's trap stands for those: Date & Time's panel checks
       AppPacks[7] before every NumToString and shows nothing without it. */
    static Handle standins[8];
    INTEGER saved = CurResFile();
    UseResFile(LM(SysMap));
    for(int i = 0; i < (int)std::size(LM(AppPacks)); i++)
    {
        if(LM(AppPacks)[i])
            continue;
        Handle h = Get1Resource("PACK"_4, i);
        if(!h && (i == 4 || i == 5 || i == 7))
        {
            if(!standins[i])
            {
                TheZoneGuard guard(LM(SysZone));
                standins[i] = NewHandleSys(16);
                if(standins[i])
                {
                    uint8_t *p = (uint8_t *)*standins[i];
                    const uint8_t header[12] = { 0x60, 0x0A, 0, 0, 'P', 'A', 'C', 'K',
                                                 0, (uint8_t)i, 0, 1 };
                    memcpy(p, header, 12);
                    uint16_t trap = 0xA9E7 + i; /* _Pack0 .. _Pack7 */
                    p[12] = trap >> 8;
                    p[13] = trap & 0xFF;
                    p[14] = 0x4E; /* RTS */
                    p[15] = 0x75;
                }
            }
            h = standins[i];
        }
        LM(AppPacks)[i] = h;
    }
    UseResFile(saved);
}

void Executor::ROMlib_load_extensions()
{
    ROMlib_install_app_packs();
    ROMlib_install_help_package(); /* before INITs that patch or ask for it */
    ROMlib_install_drag_manager();
    ROMlib_install_standard_file();
    /* CurApName as a 7.5.5 boot has it before the Finder launches: $FF
       bytes. Apple's linked-patch loaders (the Speech Manager's INIT, PC
       Exchange, Macintosh Easy Open, the System's own 'lodr') read the
       long at $918, CurApName+8, as a hook to call unless negative; the
       host program's name there sent the Speech Manager into "enix". */
    memset(LM(CurApName), 0xFF, 32);
    LM(CurApName)[0] = 0;

    /* 8.x has these by the time the Finder starts (the G3's 8.6 finds them
       without creating; tests/guest/difftest sys) */
    if(system_version >= 0x0800)
        for(OSType type : { "asup"_4, "cmnu"_4, "flnt"_4 })
        {
            GUEST<INTEGER> vref;
            GUEST<LONGINT> dirid;
            FindFolder(-32768 /* kOnSystemDisk */, type, true, &vref, &dirid);
        }

    /* Executor's own components first: the System's of the same types are
       then left out (its 'sdev's stand for sound hardware). */
    ROMlib_install_sound_output_component();
    ROMlib_install_movie_controller();
    /* The System file's own components first, as its boot code does. */
    int32_t n = ROMlib_register_components(LM(SysMap), true);
    fprintf(stderr, "[Executor] components: System registered %d\n", n);

    std::set<std::string> allow = load_allow_list();
    sort_out_disabled(allow);
    if(allow.empty())
    {
        register_component_files();
        register_quicktime_files(allow);
        return;
    }

    std::vector<Aini> extn = collect_ainis("extn"_4, "AINI"_4, allow);
    std::vector<Aini> ctrl = collect_ainis("ctrl"_4, "cdev"_4, allow);
    run_ainis(extn, -32768, -1);
    run_ainis(ctrl, -32768, -1);
    run_ainis(extn, 0, 32767);
    run_ainis(ctrl, 0, 32767);

    struct Where
    {
        OSType folder;
        const char *label;
    };
    for(Where w : { Where { "extn"_4, "Extensions" }, Where { "ctrl"_4, "Control Panels" },
                    Where { "macs"_4, "System Folder" } })
    {
        GUEST<INTEGER> vref;
        GUEST<LONGINT> dirid;
        if(FindFolder(-32768 /* kOnSystemDisk */, w.folder, false, &vref, &dirid) != noErr)
            continue;
        for(const Item &it : folder_files(vref, dirid))
        {
            /* fext too: Finder Scripting Extension's INIT installs the
               Finder's Apple event handlers (seen on a real 7.5.5 boot);
               Finder loads the rest of a Finder extension itself. And
               APPC, 8.x's control panels that are applications: Apple
               Menu Options' INIT gives the G3's 8.6 its submenus. And
               appe, background applications, whose INITs run here too
               (8.6's Control Strip Extension, ColorSync Extension); the
               Process Manager launches them once the Finder is up
               (process.cpp). */
            if(it.type != "INIT"_4 && it.type != "cdev"_4 && it.type != "RDEV"_4
               && it.type != "fext"_4 && it.type != "APPC"_4 && it.type != "appe"_4)
                continue;
            if(!inactive_extensions.count(it.catalogID) && listed(allow, to_string(it.name)))
                run_file(vref, dirid, it);
        }
    }
    /* What the INITs took from the top of RAM (BufPtr lowered: CloseView
       keeps its code there) is no longer the Process Manager's. */
    if(!ROMlib_shrink_pm_zone(LM(BufPtr)))
        fprintf(stderr, "[Executor] extensions: BufPtr lowered into a used Process Manager heap\n");
    register_component_files();
    register_quicktime_files(allow);
}

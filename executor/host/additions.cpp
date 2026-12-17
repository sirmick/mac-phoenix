// Direct boot: ordinary File Manager copies between mounted volumes.
// Only INITs need ownership tracking. Support files and preferences stay put.
#include "internal.h"
#include "hfs_sideload.h"

#include <FileMgr.h>
#include <MemoryMgr.h>
#include <OSUtil.h>
#include <file/file.h>
#include <error/error.h>
#include <rsys/extensions.h>
#include <util/string.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace executor_host::session {
using namespace Executor;

namespace {
using Path = std::vector<std::string>; // MacRoman components

struct Folder
{
    INTEGER vol;
    LONGINT id;
};

struct File
{
    Folder parent;
    std::string name;
    HFileInfo info;
};

void check(OSErr err, const std::string &what)
{
    if(err == noErr)
        return;
    fprintf(stderr, "[additions] %s (Mac error %d)\n", what.c_str(), err);
    if(ROMlib_fatal_hook)
        ROMlib_fatal_hook(what.c_str());
    fflush(stderr);
    std::_Exit(1);
}

bool lookup(Folder parent, const std::string &name, CInfoPBRec &pb)
{
    Str255 n;
    str255_from_c_string(n, name.c_str());
    pb = {};
    pb.hFileInfo.ioNamePtr = n;
    pb.hFileInfo.ioVRefNum = parent.vol;
    pb.hFileInfo.ioDirID = parent.id;
    OSErr err = PBGetCatInfo(&pb, false);
    pb.hFileInfo.ioNamePtr = nullptr;
    if(err == fnfErr)
        return false;
    check(err, name);
    return true;
}

Folder child(Folder parent, const std::string &name, bool create)
{
    CInfoPBRec pb;
    if(lookup(parent, name, pb))
    {
        if(!(pb.hFileInfo.ioFlAttrib & ATTRIB_ISADIR))
            check(dupFNErr, name);
        return {parent.vol, pb.dirInfo.ioDrDirID};
    }
    if(!create)
        return {parent.vol, 0};
    Str255 n;
    str255_from_c_string(n, name.c_str());
    GUEST<LONGINT> id;
    check(glue_DirCreate(parent.vol, parent.id, n, &id), name);
    return {parent.vol, id};
}

// Move both forks in bounded chunks, or compare them when two disks
// supply the same destination. Buffers must be guest-addressable.
void transfer(const File &source, Folder dest, const std::string &name, bool compare)
{
    Str255 from, to;
    str255_from_c_string(from, source.name.c_str());
    str255_from_c_string(to, name.c_str());
    constexpr LONGINT chunk = 32768;
    Ptr buf = NewPtrSys(compare ? 2 * chunk : chunk);
    if(!buf)
        check(memFullErr, source.name);
    for(bool resource : {false, true})
    {
        LONGINT left = resource ? source.info.ioFlRLgLen : source.info.ioFlLgLen;
        auto open = resource ? HOpenRF : HOpenDF;
        GUEST<INTEGER> in, out;
        if(!left && !compare)
            continue;
        check(open(source.parent.vol, source.parent.id, from, fsRdPerm, &in), source.name);
        check(open(dest.vol, dest.id, to, compare ? fsRdPerm : fsRdWrPerm, &out), name);
        if(compare)
        {
            GUEST<LONGINT> length;
            check(GetEOF(out, &length), name);
            if(length != left)
                check(dupFNErr, "conflicting versions of " + source.name);
        }
        while(left > 0)
        {
            GUEST<LONGINT> count = std::min(left, chunk);
            check(FSReadAll(in, &count, buf), source.name);
            if(compare)
            {
                check(FSReadAll(out, &count, buf + chunk), name);
                if(memcmp(buf, buf + chunk, count))
                    check(dupFNErr, "conflicting versions of " + source.name);
            }
            else
                check(FSWriteAll(out, &count, buf), name);
            left -= count;
        }
        check(FSClose(in), source.name);
        check(FSClose(out), name);
    }
    DisposePtr(buf);
}

struct Earlier
{
    bool operator()(const Path &a, const Path &b) const
    {
        for(size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        {
            Str255 x, y;
            str255_from_c_string(x, a[i].c_str());
            str255_from_c_string(y, b[i].c_str());
            if(int order = RelString(x, y, false, true))
                return order < 0;
        }
        return a.size() < b.size();
    }
};
using Files = std::map<Path, File, Earlier>;

template<class Visit>
void children(Folder dir, Visit visit)
{
    if(!dir.id)
        return;
    for(int i = 1; i <= 32767; ++i)
    {
        Str255 name;
        CInfoPBRec pb{};
        auto &f = pb.hFileInfo;
        f.ioNamePtr = name;
        f.ioVRefNum = dir.vol;
        f.ioDirID = dir.id;
        f.ioFDirIndex = i;
        OSErr err = PBGetCatInfo(&pb, false);
        if(err == fnfErr)
            break;
        check(err, "listing folder");
        f.ioNamePtr = nullptr;
        visit(pstring(name), pb);
    }
}

void collect(Folder dir, Path &path, Files &files)
{
    children(dir, [&](const std::string &name, const CInfoPBRec &pb) {
        const auto &f = pb.hFileInfo;
        path.push_back(name);
        bool folder = f.ioFlAttrib & ATTRIB_ISADIR;
        if(!skip_addition(path, folder, (const uint8_t *)&f.ioFlFndrInfo))
        {
            if(folder)
                collect({dir.vol, pb.dirInfo.ioDrDirID}, path, files);
            else
            {
                auto [it, added] = files.emplace(path, File{dir, path.back(), f});
                if(!added)
                {
                    const File &first = it->second;
                    if(memcmp(&first.info.ioFlFndrInfo, &f.ioFlFndrInfo, 10))
                        check(dupFNErr, "conflicting Finder info for " + path.back());
                    transfer(first, dir, path.back(), true);
                }
            }
        }
        path.pop_back();
    });
}

// The receipt is just the catalog IDs of installed INITs, big endian.
// Catalog moves keep these IDs. Replacing a file gives it a new one.
constexpr char receipt[] = "Executor Extension IDs";
std::set<LONGINT> owned_inits(Folder prefs, LONGINT add = 0)
{
    CInfoPBRec pb;
    Str255 name;
    str255_from_c_string(name, receipt);
    if(!lookup(prefs, receipt, pb))
    {
        if(!add)
            return {};
        check(HCreate(prefs.vol, prefs.id, name, "Xctr"_4, "pref"_4), receipt);
    }
    else if(pb.hFileInfo.ioFlFndrInfo.fdCreator != "Xctr"_4 || pb.hFileInfo.ioFlFndrInfo.fdType != "pref"_4)
        check(dupFNErr, receipt);
    GUEST<INTEGER> ref;
    check(HOpenDF(prefs.vol, prefs.id, name, add ? fsRdWrPerm : fsRdPerm, &ref), receipt);
    GUEST<LONGINT> length;
    check(GetEOF(ref, &length), receipt);
    std::set<LONGINT> ids;
    GUEST<LONGINT> id, count = 4;
    for(LONGINT i = 0; i <= length - 4; i += 4)
    {
        check(FSReadAll(ref, &count, (Ptr)&id), receipt);
        ids.insert(id);
    }
    if(add && ids.insert(add).second)
    {
        id = add;
        check(FSWriteAll(ref, &count, (Ptr)&id), receipt);
    }
    check(FSClose(ref), receipt);
    return ids;
}

void install(const File &src, Folder dest, Folder prefs)
{
    // A partial copy never has the final name. Retry our own scratch file.
    std::string temp = "Executor Install Temp";
    Str255 n, final;
    str255_from_c_string(final, src.name.c_str());
    CInfoPBRec pb;
    // If power went out between SetCatInfo and Rename, the scratch file
    // no longer has our marker. Leave such files alone.
    while(lookup(dest, temp, pb))
    {
        if(pb.hFileInfo.ioFlFndrInfo.fdCreator == "Xctr"_4 && pb.hFileInfo.ioFlFndrInfo.fdType == "Temp"_4)
        {
            str255_from_c_string(n, temp.c_str());
            check(HDelete(dest.vol, dest.id, n), temp);
            break;
        }
        if(temp.size() == 31)
            check(dupFNErr, temp);
        temp += "~";
    }
    str255_from_c_string(n, temp.c_str());
    check(HCreate(dest.vol, dest.id, n, "Xctr"_4, "Temp"_4), temp);
    transfer(src, dest, temp, false);
    if(!lookup(dest, temp, pb))
        check(fnfErr, temp);
    auto &f = pb.hFileInfo;
    if(src.info.ioFlFndrInfo.fdType == "INIT"_4)
        owned_inits(prefs, f.ioDirID);
    f.ioDirID = dest.id;
    f.ioNamePtr = n;
    f.ioFlFndrInfo = src.info.ioFlFndrInfo;
    f.ioFlXFndrInfo = src.info.ioFlXFndrInfo;
    f.ioFlCrDat = src.info.ioFlCrDat;
    f.ioFlMdDat = src.info.ioFlMdDat;
    check(PBSetCatInfo(&pb, false), src.name);
    check(HRename(dest.vol, dest.id, n, final), src.name);
}
}

void install_additions(const std::vector<std::string> &images)
{
    WDPBRec wd{};
    wd.ioVRefNum = LM(BootDrive);
    check(PBGetWDInfo(&wd, false), "boot folder");
    Folder sys{wd.ioWDVRefNum, wd.ioWDDirID};
    Folder prefs = child(sys, "Preferences", false);
    auto owned = prefs.id ? owned_inits(prefs) : std::set<LONGINT>{};
    Files files;
    for(const auto &image : images)
    {
        INTEGER vol = mounted_volume(image);
        if(!vol || vol == sys.vol)
            check(nsvErr, image);
        Folder additions = child({vol, 2}, "System Folder Additions", false);
        Path path;
        if(additions.id)
            collect(additions, path, files);
    }

    // A missing disk narrows the usual allow list. The existing sorter
    // moves the INIT to Disabled and restores it when it is needed again.
    inactive_extensions.clear();
    if(!owned.empty())
        for(auto folder : {"Extensions", "Extensions (Disabled)"})
        {
            Folder dir = child(sys, folder, false);
            children(dir, [&](const std::string &name, const CInfoPBRec &pb) {
                const auto &f = pb.hFileInfo;
                if((f.ioFlAttrib & ATTRIB_ISADIR) || !owned.count(f.ioDirID))
                    return;
                auto it = files.find({"Extensions", name});
                if(it == files.end())
                    inactive_extensions.insert(f.ioDirID);
                else
                {
                    transfer(it->second, dir, name, true);
                    files.erase(it);
                }
            });
        }

    // Each fork uses whole allocation blocks. Check the missing files
    // before copying. Catalog growth can still exhaust the disk.
    HParamBlockRec volume{};
    volume.volumeParam.ioVRefNum = sys.vol;
    check(PBHGetVInfo(&volume, false), "startup volume");
    const LONGINT block = volume.volumeParam.ioVAlBlkSiz;
    if(block <= 0)
        check(paramErr, "invalid allocation block size");
    int64_t needed = 0;
    for(auto it = files.begin(); it != files.end();)
    {
        auto &[path, src] = *it;
        Folder dest = sys;
        for(size_t i = 0; dest.id && i + 1 < path.size(); ++i)
            dest = child(dest, path[i], false);
        CInfoPBRec pb;
        if(dest.id && lookup(dest, src.name, pb))
        {
            it = files.erase(it); // never replace existing files, including preferences
            continue;
        }
        for(int64_t size : {src.info.ioFlLgLen.get(), src.info.ioFlRLgLen.get()})
            needed += (size + block - 1) / block;
        ++it;
    }
    if(needed > volume.volumeParam.ioVFrBlk)
        check(dskFulErr, "not enough space on startup volume for System Folder additions");

    if(!files.empty() && !prefs.id)
        prefs = child(sys, "Preferences", true);
    for(const auto &[path, src] : files)
    {
        Folder dest = sys;
        for(size_t i = 0; i + 1 < path.size(); ++i)
            dest = child(dest, path[i], true);
        install(src, dest, prefs);
    }
    if(!files.empty())
        check(FlushVol(nullptr, sys.vol), "flushing System additions");
    fprintf(stderr, "[additions] %zu installed, %zu inactive INITs\n", files.size(), inactive_extensions.size());
}
} // namespace executor_host::session

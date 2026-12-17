/* Copyright 1986, 1988, 1989, 1990, 1995 by Abacus Research and
   Development, Inc.  All rights reserved.

   shutdown.c; ShutDown Manager routines */

#include <base/common.h>

#include <base/cpu.h>
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#include <ShutDown.h>
#include <SegmentLdr.h>

#include <rsys/segment.h>
#include <rsys/process.h>
#include <ResourceMgr.h>
#include <hfs/hfs.h>

using namespace Executor;

// System 7.5 registers a driver-stage procedure to remove Shutdown Check.
// Executor closes the drivers and volumes together in ROMlib_OurClose.
// Only this stage is supported. Run it while the file system is available.
static std::vector<ProcPtr> driver_procs;

static void shutdown_drivers()
{
    while(!driver_procs.empty())
    {
        ProcPtr proc = driver_procs.back();
        driver_procs.pop_back();
        EM_D0 = sdOnDrivers;
        execute68K(US_TO_SYN68K(proc));
    }
}

/* MacPhoenix: power off ends the machine, every process with it (with
   several processes, ExitToShell would only end the caller). Resource files are
   closed (changed maps written) and every volume unmounted, as ExitToShell
   does: a DOS disk's file system writes back, HFS volumes are flushed.
   The other processes' resource files are written first, as their
   ending would. */
void Executor::C_ShutDwnPower()
{
    shutdown_drivers();
    ROMlib_update_other_processes_resource_files();
    CloseResFile(0);
    ROMlib_OurClose();
    ROMlib_exit = true;
    fprintf(stderr, "[Executor] ShutDwnPower: powering off\n");
    fflush(nullptr);
    /* _exit: atexit handlers would unmap the video buffer under the host's
       frame loop; the parent clears the IPC state when we are gone. Status
       0, as the ROM machines' guest shutdown (ShutdownEmulator): a normal
       end, not one the web UI reports. */
    _exit(0);
}

/* MacPhoenix: restart ends the machine as power off does, with the status
   the parent takes for a restart (IPC_EXIT_GUEST_RESTART, ipc_protocol.h):
   it starts the child again, as a ROM machine reboots. */
void Executor::C_ShutDwnStart()
{
    shutdown_drivers();
    ROMlib_update_other_processes_resource_files();
    CloseResFile(0);
    ROMlib_OurClose();
    ROMlib_exit = true;
    fprintf(stderr, "[Executor] ShutDwnStart: restarting\n");
    fflush(nullptr);
    _exit(75);
}

void Executor::C_ShutDwnInstall(ProcPtr shutdown_proc, int16_t flags)
{
    if(shutdown_proc && (flags & sdOnDrivers))
        driver_procs.push_back(shutdown_proc);
    if(flags & ~sdOnDrivers)
        warning_unimplemented("");
}

void Executor::C_ShutDwnRemove(ProcPtr shutdown_proc)
{
    driver_procs.erase(std::remove(driver_procs.begin(), driver_procs.end(), shutdown_proc),
                       driver_procs.end());
}

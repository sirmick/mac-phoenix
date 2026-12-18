#pragma once
#include <functional>
#include <set>
#include <cstdint>

namespace Executor
{
// Direct boot can install files before fonts open and narrow the INIT
// allow list to the extensions needed by the currently inserted disks.
inline std::function<void()> install_system_additions;
inline std::set<int32_t> inactive_extensions;

/* MacPhoenix (extensions.cpp): run the allowed extensions' INITs, as the
   System's loader does before the Finder starts. */
void ROMlib_load_extensions();

/* AppPacks holding the System file's PACK 0-7, as InitAllPacks leaves them
   (Apple's System file only; nothing otherwise). */
void ROMlib_install_app_packs();
void ROMlib_install_system_packs();
}

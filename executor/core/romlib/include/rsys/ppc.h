#pragma once
#include <cstdint>

/* MacPhoenix: the PPC Toolbox (ppc.cpp). */
namespace Executor
{
/* A process's partition [lo, hi) went: its ports close. */
void ROMlib_ppc_process_exit(uint32_t lo, uint32_t hi);
}

#pragma once

namespace Executor
{
// Diagnostic only. No guest addresses or file reference numbers in the trace.
void trace_boot_maps(const char *stage);
}

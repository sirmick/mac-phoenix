#include "Types.r"
#include "Finder.r"
#include "Processes.r"
resource 'SIZE' (-1) {
    reserved, acceptSuspendResumeEvents, reserved, canBackground,
    doesActivateOnFGSwitch, backgroundAndForeground, dontGetFrontClicks,
    ignoreAppDiedEvents, is32BitCompatible, isHighLevelEventAware,
    onlyLocalHLEvents, notStationeryAware, dontUseTextEditServices,
    isDisplayManagerAware, reserved, reserved,
    2048 * 1024, 1024 * 1024
};

resource 'BNDL' (128) {
    'AxTm', 0, { 'FREF', { 0, 128 }, 'ICN#', { 0, 128 } }
};
resource 'FREF' (128) { 'APPL', 0, "" };
type 'AxTm' as 'STR ';
resource 'AxTm' (0) { "Executor Terminal" };
data 'ICN#' (128) {
    $"00000000 00000000 3FFFFFFC 40000002"
    $"9FFFFFF9 BFFFFFED BFFFFFED BFFFFFED"
    $"BFFFFFED BCFFFFED BE7FFFED BF3FFFED"
    $"BF9FFFED BF3FFFED BE7FFFED BCFFFFED"
    $"BFF01FED BFFFFFED BFFFFFED BFFFFFED"
    $"BFFFFFED 9FFFFFF9 80000001 80000031"
    $"40000002 3FFFFFFC 01800180 030000C0"
    $"07FFFFE0 00000000 00000000 00000000"
    $"00000000 00000000 3FFFFFFC 7FFFFFFE"
    $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    $"7FFFFFFE 3FFFFFFC 01FFFF80 03FFFFC0"
    $"07FFFFE0 00000000 00000000 00000000"
};

#pragma once

/* Private 68k entry returned by Gestalt('AxTm'). D0 operation/result,
 * A0 bytes, D1 length, A1 optional Pascal name. Guest RAM only. */
enum
{
    terminalSelector = 0x4178546d
};

enum
{
    termOpen = 1,
    termLoad,
    termStart,
    termInput,
    termRead,
    termStatus,
    termClose
};

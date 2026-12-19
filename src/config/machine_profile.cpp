#include "machine_profile.h"
#include <cstdio>

static const MachineProfile profile_se = {
    "se",
    0x0276,         // rom_version
    0x400000,       // rom_base_mac (fixed at 4MB for 24-bit)
    0x400000,       // max_ram (4MB limit)
    0,              // cpu_type = 68000
    false,          // fpu
    true,           // twenty_four_bit
    0,              // model_id (unused: only patch_rom_32 reads it)
    -33,            // disk_refnum
    512,            // screen_width
    342,            // screen_height
    true,           // mono_framebuffer
    64              // screen_row_bytes
};

static const MachineProfile profile_macii = {
    "macii",
    0x0178,         // rom_version
    0x800000,       // rom_base_mac (8MB, 24-bit: $40800000 masked)
    0x800000,       // max_ram (8MB limit in 24-bit mode)
    2,              // cpu_type = 68020
    false,          // fpu (optional)
    true,           // twenty_four_bit
    0,              // model_id (Gestalt 6 = Mac II; unused: only patch_rom_32 reads it)
    -33,            // disk_refnum (FINDSTARTUPDEVICE range)
    640,            // screen_width
    480,            // screen_height
    false,          // mono_framebuffer (color!)
    0               // screen_row_bytes (computed by video driver)
};

// Mac IIci ($368CADFE): a $067C ROM like the Quadra's, so patch_rom_32, but
// laid out like the Mac II -- RAM, ROM at $800000, ScratchMem and frame
// buffer all below 16MB -- so it runs in 24-bit mode (System 6). The ROM's
// 32-bit addresses ($40800000, $Fsxxxxxx) wrap onto that through the mask,
// as the real machine's MMU maps them.
static const MachineProfile profile_iici = {
    "iici",
    0x067c,         // rom_version
    0x800000,       // rom_base_mac ($40800000 masked)
    0x800000,       // max_ram (8MB limit in 24-bit mode)
    3,              // cpu_type = 68030
    true,           // fpu (the optional 68882)
    true,           // twenty_four_bit
    5,              // model_id (Gestalt 11 = Mac IIci)
    -33,            // disk_refnum (a SCSI unit, as System 6's Finder expects)
    640,            // screen_width
    480,            // screen_height
    false,          // mono_framebuffer
    0               // screen_row_bytes
};

static const MachineProfile profile_quadra = {
    "quadra",
    0x067c,         // rom_version
    0,              // rom_base_mac (0 = use ram_size)
    0,              // max_ram (0 = no limit)
    4,              // cpu_type = 68040
    true,           // fpu
    false,          // twenty_four_bit
    14,             // model_id
    -63,            // disk_refnum
    640,            // screen_width
    480,            // screen_height
    false,          // mono_framebuffer
    0               // screen_row_bytes
};

static const MachineProfile profile_quadra_pmmu = [] {
    MachineProfile profile = profile_quadra;
    profile.name = "quadra-pmmu";
    profile.pmmu = true;
    return profile;
}();

static const MachineProfile* g_profile = &profile_quadra;

void set_machine_profile(uint16_t rom_version, uint32_t rom_checksum, bool quadra_pmmu)
{
    if (rom_checksum == 0x368CADFE) {
        g_profile = &profile_iici;
    } else if (rom_version == 0x0276) {
        g_profile = &profile_se;
    } else if (rom_version == 0x0178) {
        g_profile = &profile_macii;
    } else {
        g_profile = quadra_pmmu ? &profile_quadra_pmmu : &profile_quadra;
    }
    fprintf(stderr, "[MachineProfile] Selected: %s (ROM version 0x%04x)\n",
            g_profile->name, rom_version);
}

const MachineProfile& machine_profile()
{
    return *g_profile;
}

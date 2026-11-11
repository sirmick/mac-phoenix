/* Copyright 1992 - 1999 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

/* Forward declarations in Gestalt.h (DO NOT DELETE THIS LINE) */

#include <base/common.h>
#include <MemoryMgr.h>
#include <Gestalt.h>

#include <prefs/prefs.h>
#include <sound/soundopts.h>
#include <rsys/helppkg.h>
#include <mman/mman.h>
#include <rsys/gestalt.h>
#include <rsys/opentransport.h>
#include <rsys/quicktime.h>
#include <rsys/version.h>
#include <base/functions.impl.h>
#include <base/traps.impl.h>

#include <vector>

using namespace Executor;

typedef struct
{
    OSType selector;
    /*LONGINT*/
    intptr_t value;
} gestaltentry_t;

#define UNKNOWN 0xFFFF

/* MacPhoenix: PowerPC code runs (gestalt_set_system_version): a Power Mac */
static bool power_mac;

static gestaltentry_t gtable[] = {
    {
        /* MacPhoenix: the bits, not their numbers (that was 3: "not 32-bit
           capable" in TattleTech); 7 on the Quadra and the G3 */
        gestaltAddressingModeAttr,
        1 << gestalt32BitAddressing | 1 << gestalt32BitSysZone | 1 << gestalt32BitCapable,
    },

    /*
 * note: PageMaker 4.2 does a Gestalt call for the AliasMgr and then
 *	 proceeds to use the Alias Manager, even if we say it's not
 *	 present.  However, it will avoid use of the Alias Manager
 *	 if the Gestalt call itself returns an error.  This doesn't
 *	 appear to be within spec (IMVI), but it looks like we should
 *	 just not know the descriptors that we don't support.  Boo.
 *
 *       MacInTax '93 does the same thing with the Edition Manager that
 *	 PageMaker does with the Alias Manager.  It's unclear how widespread
 *	 this problem is.
 *
 *	 Claris Works does the same thing with Apple Events... bad!
 */

    /*  gestaltAliasMgrAttr,	0,	*/
    /*  gestaltApplEventsAttr,	0,	*/
    /*  gestaltAppleTalkVersion,	0,	*/
    /*  gestaltAUXVersion,		UNKNOWN,*/ /* Should return gestaltUnknownErr */
    /*  gestaltConnMgrAttr,		0,	*/
    /*  gestaltCRMAttr,		0,	*/
    /*  gestaltCTBVersion,		UNKNOWN,*/ /* should return gestaltUnknownErr */
    /*  gestaltDBAccessMgrAttr,	0,	*/
    {
        /* MacPhoenix: the bit, not its number (that was 0: "absent"); the
           Quadra and the G3 answer 1 */
        gestaltDITLExtAttr, 1 << gestaltDITLExtPresent,
    },
    /*  gestaltEasyAccessAttr,	gestaltEasyAccessOff,	*/

    /*  gestaltEditionMgrAttr,	0, */

    { gestaltFindFolderAttr, 1 },

    /* MacPhoenix: 7 on real 7.5.5 (outline fonts, PostScript-font fix,
       TrueType-in-ROM bits; read with MacPerl's Mac::Gestalt). MacPerl
       won't start without it ("requires System 7.0 or later"). */
    { gestaltFontMgrAttr, 7 },
    /* MacPhoenix: + the File System Manager (bit 2) and its loading a
       file system's code at first use (bit 3), file/fsm.cpp; PC Exchange
       installs only with both. */
    {
        gestaltFSAttr, gestaltStandardFile58 | gestaltHasFSSpecCalls | (1 << 2) | (1 << 3),
    },
    /*  gestaltFXfrMgrAttr,		0,	*/
    /*  gestaltHardwareAttr,	0,	*/
    /*  gestaltHelpMgrAttr,		0,	*/
    /* MacPhoenix: gestaltScrollingThrottle and gestaltSquareMenuBar, as
       the Quadra and the G3 answer on 7.6.1 and 8.6 */
    { gestaltMiscAttr, 3 },
    /*  gestaltNotificatinMgrAttr,	0,	*/
    /*  gestaltNuBusConnectors,	0,	*/
    /*  gestaltOSAttr,		0,	*/
    /* MacPhoenix: the pop-up menu CDEF (ctl/ctlPopup.cpp), as every
       System 7 and 8 answers */
    { gestaltPopupAttr, 1 },
    /*  gestaltPowerMgrAttr,	0,	*/
    /*  gestaltPPCToolboxAttr,	0,	*/
    /*  gestaltResourceMgrAttr,	0,	*/
    /*  gestaltScriptCount,		0,	*/
    /*  gestaltScriptMgrVersion,	UNKNOWN,*/ /* should return gestaltUnknownErr */
    /*  gestaltSerialAttr,		0,	*/
    {
        /* MacPhoenix: + gestaltSoundIOMgrPresent (bit 3); no input device.
           Stereo output, stereo mixing and 16-bit data (bits 0, 1, 12): the
           sound sent out is 48 kHz 16-bit stereo, and Sound Manager 3's
           games check them ("out-of-date Sound Manager": Afterlife, OIDS).
           The Quadra 650 on 7.6.1 answers $1C7F, input bits included. */
        gestaltSoundAttr, 0x1C0B,
    },
    {
        gestaltSpeechAttr, 0x0001
    },
/*  gestaltStdNBPAttr,		0,	*/
/*  gestaltTermMgrAttr,		0,	*/
/*  gestaltParityAttr,		0,	*/

/* The trap tables live in guest memory at fixed addresses (base/trapglue.h),
 * so these are guest addresses, not host pointers. The host pointers
 * tooltraptable/ostraptable are set only once the tables exist, after this
 * table's static initialization. */
    {
        gestaltExtToolboxTable, TOOLTRAPTABLE_ADDR + 0x200 * sizeof(TrapTableEntry),
    },
    {
        gestaltToolboxTable, TOOLTRAPTABLE_ADDR,
    },
    {
        gestaltOSTable, OSTRAPTABLE_ADDR,
    },

    /* MacPhoenix: gestalt68040FPU, as a Quadra 650 answers. The core is a
       68040 with its FPU (cpu/syn68k_common.cpp); Photoshop 4.0 refuses
       to start without one ("lacks the required hardware"). */
    {
        gestaltFPUType, 3,
    },
    /* MacPhoenix: the keyboard KbdType says (init.cpp: 5, an ISO Apple
       Extended Keyboard), gestaltExtISOADBKbd, as the Quadra and the G3
       answer (was gestaltMacKbd) */
    {
        gestaltKeyboardType, 9,
    },
    {
        gestaltLogicalPageSize, 4 * 1024, /* MacPhoenix: the Quadra's and the G3's */
    },
    /* MacPhoenix: the processor's and the bus's clock, a Power Mac's only
       (gestaltProcClkSpeed, gestaltBusClkSpeed: 100 MHz on mame-ppc's G3) */
    { "pclk"_4, 100000000 },
    { "bclk"_4, 100000000 },
    /* MacPhoenix: the Name Registry (nameregistry.cpp), a Power Mac's only:
       0, as the G3 answers on 7.6.1 and 8.6 (the Quadra doesn't) */
    { "nreg"_4, 0 },
    {
        gestaltLogicalRAMSize, (LONGINT)3 * 1024 * 1024,
    },
    {
        /* MacPhoenix: Executor's low memory ends at 0x2000, where the
           System heap starts (lastlowglobal; the Quadra answers 0x2000, the
           G3 0x3000) */
        gestaltLowMemorySize, 0x2000,
    },
    /* MacPhoenix: real and user-visible RAM, as 8.6 answers on the G3
       (the RAM size; 8.x only, gestalt_set_memory_size) */
    { "rram"_4, (LONGINT)3 * 1024 * 1024 },
    { "uram"_4, (LONGINT)3 * 1024 * 1024 },
    {
        gestaltMMUType, gestaltNoMMU,
    },
    {
        gestaltPhysicalRAMSize, (LONGINT)3 * 1024 * 1024,
    },
    {
        gestaltProcessorType, gestalt68040,
    },

#if defined(powerpc) || defined(__ppc__)
    {
        gestaltNativeCPUtype, gestaltCPU750,
    },
    {
        gestaltMachineType, gestaltMacQuadra610,
    }, /* change this */

    {
        gestaltSysArchitecture, gestaltPowerPC,
    },
    // FIXME: #warning questionable gestalt values for StuffitExpander
    { "thds"_4, 0 },
#else
    {
        gestaltNativeCPUtype, gestaltCPU68040,
    },
    /* MacPhoenix: a 68k Mac, as 7.5.5 says on a Quadra. Without it the
       CFM-68K Runtime Enabler's second INIT spun forever. */
    {
        gestaltSysArchitecture, gestalt68k,
    },
    /* MacPhoenix: the Thread Manager (process.cpp): gestaltThreadMgrPresent
       and gestaltSpecificMatchSupport, as System 7.5's answers. */
    { "thds"_4, 3 },
    /* MacPhoenix: was gestaltMacQuadra610; a real 7.5.5 boot under
       Basilisk II reports 20 ('mach' in its Gestalt table). */
    {
        gestaltMachineType, 20,
    },
#endif
    /* MacPhoenix: was PowerPC-only, 0x3FF. Bit 10 added: Finder 7.5.5 hands
       the Process Manager its drag hooks (OSDispatch $55, SetProcessDragHooks)
       only when it is set, as it does on real 7.5.5. */
    { gestaltOSAttr, 0x7FF },

    /* MacPhoenix: values from a real 7.5.5 boot (Quadra 650, no extensions).
       Display Manager 2.0.6: Finder registers a notify proc only when 'dply'
       is present. 'hdwr' is the ROM's value for the Quadra's lowmem flags
       plus bit 19 set by the System's patch (bits 17 and 24 are a guess). */
    { "dply"_4, 7 },
    { "dplv"_4, 0x00020006 },
    { "hdwr"_4, 0x0008489D },
    { "vm  "_4, 0 }, /* no virtual memory (the Quadra, VM off) */
    /* The Component Manager's version (component.cpp; on 7.5.5 a Gestalt
       function calling ComponentDispatch $19). 3.0 is a guess. */
    { "cpnt"_4, 0x00030000 },
    /* Alias Manager present (and bits 1-2), as on 7.5.5; Script Editor
       won't run without it. */
    { "alis"_4, 7 },

#if defined(ORIGINAL_QD)
    {
        gestaltQuickdrawVersion, gestaltOriginalQD,
    },
#else
    /*
 * Star Trek demo needs 32-bit QD 1.1 at least.
 */
    { gestaltQuickdrawVersion, gestalt32BitQD13 },
#endif
    /* MacPhoenix: grayishTextOr too (qStdRgn.cpp draws it; 8.6 has bits
       0-5): WordPerfect 3.5's menus dim disabled items with it when it is
       there, by dithering when not */
    { gestaltQuickdrawFeatures, ((1 << gestaltHasColor)
                                 | (1 << gestaltHasDeepGWorlds)
                                 | (1 << gestaltHasDirectPixMaps)
                                 | (1 << gestaltHasGrayishTextOr)) },

    /* MacPhoenix: the extended Time Manager (InsXTime, which the 8.6
       Finder uses; time/time.cpp) */
    {
        gestaltTimeMgrVersion, 3, /* gestaltExtendedTimeMgr */
    },
    /* MacPhoenix: Gestalt 6 on 7.x (the Quadra's and the G3's 7.6.1;
       GestaltValue & co. are here), 7 from 8.0 (below) */
    {
        gestaltVersion, 6,
    },
    /* MacPhoenix: the System's machine icon (-16396), as the Quadra and
       the G3 answer; was gestaltUnknownErr (Speedometer's Hardware
       Information shows it) */
    {
        gestaltMachineIcon, -16396,
    },
    {
        gestaltROMSize, (LONGINT)128 * 1024,
    },
    {
        gestaltROMVersion, 0x7c,
    },
    {
        gestaltSystemVersion, 0x607,
    },
    {
        gestaltTextEditVersion, gestaltTE1,
    },

#if 0
// FIXME: #warning DO NOT CHECK THIS IN
  { T ('d', 'r', 'a', 'g'),	0, },
#endif

    /* The following will be ignored unless they are specifically enabled
   by the corresponding ROMlib_pretend_xxx flags */

    { gestaltHelpMgrAttr, 1 }, /* must be 1 */
    /* MacPhoenix: smVersion's value (script.cpp); always answered */
    { gestaltScriptMgrVersion, 0x0750 },
    /* MacPhoenix: present, translation-aware: a 7.6.1 Quadra's 3 */
    { gestaltEditionMgrAttr, 3 },
    /* MacPhoenix: one script system, Roman: 7.6.1's Quadra and 8.6's G3
       answer 1 (Canvas 5 can't initialize without it) */
    { gestaltScriptCount, 1 },
    /* MacPhoenix: QuickTime 2.5's, once Executor's own QuickTime has them
       (rsys/quicktime.h); 'qtim' the QuickTime™ file's version where its
       components are registered (extensions.cpp) */
    { "qtim"_4, 0x02508000 },
    { "icmp"_4, 0x12 },
    /* gestaltAliasMgrAttr: 7, above (MacPhoenix) */

#define SYSTEM_7_EXTRAS 2

    {
        gestaltStandardFileAttr, gestaltStandardFile58,
    },
    { gestaltAppleEventsAttr, 1 }, /* got away with 0, but that may
				        give us trouble elsewhere */

#if defined(THESE_REALLY_ARENT_NEEDED)
    { "icmp"_4, 17 }, /* QuickTime ... don't want this! */
    { "sysa"_4, 0x4F30 },
    { gestaltOSAttr, 0x3FF },
    { gestaltPopupAttr, 1 }, /* perhaps we should admit to this */
    { gestaltFontMgrAttr, 7 },
#endif

};

typedef struct gestalt_link_str
{
    OSType selector;
    SelectorFunctionUPP selectorFunction;
    struct gestalt_link_str *next;
} gestalt_link_t;

static gestalt_link_t *gestalt_head;

static gestalt_link_t *
find_selector_on_list(OSType selector)
{
    gestalt_link_t *gp;

    for(gp = gestalt_head; gp && gp->selector != selector; gp = gp->next)
        ;
    return gp;
}

/* MacPhoenix: selectors that answer a stored value (System 7.5's
   GestaltValue calls, trap $ABF1).  Apple's keeps them as selector
   functions in the System heap; a host list does the same job, consulted
   before the function list. */
struct gestalt_value_t
{
    OSType selector;
    int32_t value;
};
static std::vector<gestalt_value_t> gestalt_values;

static gestalt_value_t *find_value(OSType selector)
{
    for(auto &v : gestalt_values)
        if(v.selector == selector)
            return &v;
    return nullptr;
}

/* MacPhoenix: what a selector answers from a System version on
   (docs/executor/MacOS8-9.md, "One Toolbox for 7, 8 and 9"); values as
   Mac OS 9.0.4 gives them on the G3 (a probe's Gestalt calls). Managers
   whose code is the 8.x System's own libraries (Appearance, Icon
   Services) are there when Executor runs that System; the 8.x Finder
   quits at once without 'appr'. */
static gestaltentry_t since_table[] = {
    { "appr"_4, 0x00000001 }, /* the Appearance Manager (8.0) */
    { "apvr"_4, 0x00000110 }, /* ... 1.1, as in 8.5 and 8.6 */
    /* the Icon Utilities (icon.cpp; 7.6.1's 1), then Icon Services (8.5) */
    { "icon"_4, 0x00000001 },
    { "icon"_4, 0x0000001F },
    { "cfrg"_4, 0x00000001 }, /* the Code Fragment Manager */
    { "cltn"_4, 0x01108000 }, /* the Collection Manager 1.1 (collections.cpp) */
    /* measured on the G3 with 8.6 (tests/guest/difftest/sys.c) */
    { "menu"_4, 0x00000001 }, /* the 8.5 Menu Manager (MenusLib's calls) */
    { "mixd"_4, 0x00000001 }, /* Mixed Mode */
    { "rsrc"_4, 0x00000003 }, /* partial resources, override maps */
    { "nmgr"_4, 0x00000001 }, /* the Notification Manager (notify.cpp) */
    /* Window Manager 2.0 (wind/windMgr8.cpp); not yet bit 2, floating
       windows as a layer of their own (8.6: 5) */
    { "wind"_4, 0x00000001 },
    /* QuickDraw Text 1.0 (gestaltQDTextVersion, 8.5's): its FontManager
       library is Executor's (quickdraw/fontmgr85.cpp) */
    { "qdtx"_4, 0x00000100 },
    /* System Update 1.0, as 7.6.1 on the Quadra and the G3 and 8.6 on the
       G3 answer */
    { "sysu"_4, 0x01008000 },
    /* the 8.x Dialog Manager (dial/dialMgr8.cpp) and Control Manager
       (Appearance's controls), present; the processor family (a PowerPC
       750's, as 'cput'): 8.6 on the G3 */
    { "dlog"_4, 0x00000001 },
    { "cntl"_4, 0x00000001 },
    { "cpuf"_4, 0x00000108 },
};
/* the Notification Manager's and the Resource Manager's from 7.0: a
   Quadra on 7.6.1 answers them (tests/guest/gestalt) */
static const uint16_t since_versions[std::size(since_table)] = {
    0x0800, 0x0800, 0x0700, 0x0850, 0x0800, 0x0800,
    0x0850, 0x0800, 0x0700, 0x0700,
    0x0850, 0x0850,
    0x0760, 0x0800, 0x0800, 0x0800,
};

static gestaltentry_t *
find_selector_in_table(OSType selector, gestaltentry_t table[],
                       int table_length)
{
    INTEGER i;
    gestaltentry_t *retval;

    if(system_version < 0x700 && table == gtable)
        table_length -= SYSTEM_7_EXTRAS;

    switch(selector)
    {
        case gestaltHelpMgrAttr:
            if(!ROMlib_pretend_help && !ROMlib_help_package_p())
                selector = -1;
            break;
        /* MacPhoenix: the Script Manager (script.cpp) is no longer hidden
           behind ROMlib_pretend_script; see patches.cpp's ScriptUtil. */
        /* MacPhoenix: every System 7 has the Edition Manager and
           applications require it (Photoshop 4.0: "lacks the required
           hardware or system software"); Executor's is edition.cpp */
        case gestaltEditionMgrAttr:
            if(!ROMlib_pretend_edition && system_version < 0x700)
                selector = -1;
            break;
        /* MacPhoenix: the Alias Manager resolves records now (alias.cpp);
           no longer hidden behind ROMlib_pretend_alias. */
        case "pclk"_4:
        case "bclk"_4:
        case "nreg"_4:
            if(!power_mac)
                selector = -1;
            break;
        case "rram"_4:
        case "uram"_4:
            if(system_version < 0x0800)
                selector = -1;
            break;
        case gestaltSpeechAttr:
            if(!ROMlib_speech_enabled)
                selector = -1;
            break;
        case "qtim"_4:
            if(!ROMlib_movie_toolbox_present())
                selector = -1;
            break;
        case "icmp"_4:
            if(!ROMlib_icm_present())
                selector = -1;
            break;
    }

    for(i = 0; i < table_length && table[i].selector != selector; ++i)
        ;
    if(i < table_length)
        retval = &table[i];
    else
        retval = 0;

    if(!retval && table == gtable)
        for(size_t j = 0; j < std::size(since_table); j++)
            if(since_table[j].selector == selector
               && (system_version >= since_versions[j]
                   /* CFM and Mixed Mode with PowerPC code on 7.x
                      (--executor-ppc), as on a Power Mac (Mac OS Easy Open
                      registers its PowerPC library with CFM; TattleTech
                      reads the Name Registry with both) */
                   || ((selector == "cfrg"_4 || selector == "mixd"_4) && ROMlib_prefer_ppc)))
                retval = &since_table[j];

    return retval;
}

static void
replace_selector_in_table(OSType selector, LONGINT new_value,
                          gestaltentry_t table[], int table_length)
{
    gestaltentry_t *gp;

    gp = find_selector_in_table(selector, table, table_length);
    if(gp)
        gp->value = new_value;
}

#define REPLACE_SELECTOR_IN_TABLE(selector, new_value, table) \
    replace_selector_in_table(selector, new_value, table, std::size(table))

void
Executor::gestalt_set_memory_size(uint32_t size)
{
    /* MacPhoenix: the table itself, whatever System answers which */
    for(auto &e : gtable)
        if(e.selector == gestaltLogicalRAMSize || e.selector == gestaltPhysicalRAMSize
           || e.selector == "rram"_4 || e.selector == "uram"_4)
            e.value = size;
}

void
Executor::gestalt_set_quicktime_version(uint32_t version)
{
    REPLACE_SELECTOR_IN_TABLE("qtim"_4, version, gtable);
}

void
Executor::gestalt_set_system_version(uint32_t version)
{
    REPLACE_SELECTOR_IN_TABLE(gestaltSystemVersion, version, gtable);
    /* MacPhoenix: each answer below is set both ways, so that a later
       call (another System, --executor-ppc changed) leaves no answer of
       the earlier one behind. */
    bool ppc = version >= 0x0800 || ROMlib_prefer_ppc;
    bool system8 = version >= 0x0800;
    /* gestaltThreadsLibraryPresent (bit 2) with PowerPC code: an 8.x
       System's (PowerPC only) and --executor-ppc's, ThreadsLib being
       Executor's. The 8.6 Finder takes its thread task reference only with
       it, and its threads wait on that reference (opening a window). */
    REPLACE_SELECTOR_IN_TABLE("thds"_4, ppc ? 7 : 3, gtable);
    /* PowerPC code runs (an 8.x System, or --executor-ppc on 7.x): the
       machine is a Power Mac, the one mame-ppc's G3 says it is on 7.6.1 and
       8.6 alike (tests/guest/gestalt): machine 67, a PowerPC 750 at 100 MHz
       on a 100 MHz bus, its 68k emulator a 68020 with no FPU, the PowerPC
       MMU. Otherwise the Quadra the 68k ROM machine is: machine 20, a
       68040 with its FPU, no MMU (as it answers). The architecture says
       PowerPC from 7.6 on: 7.5.5's System components then take their
       PowerPC side, and one of them runs wild at boot (tests-7.5.5 with
       --executor-ppc: no BridgeAgent, guest_suite_ppc_executor), so on 7.5.5
       it stays 68k. TattleTech reads the Name Registry (nameregistry.cpp)
       only on a PowerPC architecture. The selectors only a Power Mac has
       ('nreg', 'pclk', 'bclk') go with the architecture, so 7.5.5 with
       PowerPC code has none of them. */
    bool ppc_architecture = system8 || (ppc && version >= 0x0760);
    REPLACE_SELECTOR_IN_TABLE(gestaltSysArchitecture, ppc_architecture ? gestaltPowerPC : gestalt68k, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltNativeCPUtype, ppc ? gestaltCPU750 : gestaltCPU68040, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltMachineType, ppc ? 67 : 20, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltProcessorType, ppc ? 3 /* gestalt68020 */ : gestalt68040, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltFPUType, ppc ? 0 : 3, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltMMUType, ppc ? 5 : gestaltNoMMU, gtable);
    /* the machine's hardware attributes: the G3's (7.6.1 and 8.6), the
       Quadra's as 7.6.1 answers them (bit 24 more than the table's 7.5.5
       value) */
    REPLACE_SELECTOR_IN_TABLE("hdwr"_4, ppc ? 0x41680011 : version >= 0x0760 ? 0x0108489D : 0x0008489D, gtable);
    power_mac = ppc_architecture;
    /* An 8.x System runs on PowerPC Macs only: a G3, as the G3 the 8.6 and
       9.0.4 images come from (Microsoft's installers refuse a 68k Mac).
       As 8.6 answers them on the G3: the Script Manager's version is the
       System's; Apple events with scripting support and the Object Support
       Library in the System (ObjectSupportLib's calls are Executor's);
       Gestalt 7 (GestaltValue & co.); no MFS volumes, HFS Plus ones from
       8.1. 7.x: the table's own values. */
    REPLACE_SELECTOR_IN_TABLE(gestaltScriptMgrVersion, system8 ? version : 0x0750, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltAppleEventsAttr, system8 ? 7 : 1, gtable);
    REPLACE_SELECTOR_IN_TABLE(gestaltVersion, system8 ? 7 : 6, gtable);
    gestaltentry_t *fs = find_selector_in_table(gestaltFSAttr, gtable, std::size(gtable));
    if(fs)
    {
        fs->value &= ~(1 << 8 | 1 << 9);
        if(system8)
            fs->value |= 1 << 8 | (version >= 0x0810 ? 1 << 9 : 0);
    }
}


static OSErr
gestalt_helper(OSType selector, GUEST<LONGINT> *responsep, Boolean searchlist,
               gestaltentry_t table[], int length)
{
    OSErr retval;
    gestalt_link_t *gp;

    retval = gestaltUndefSelectorErr;

    if(selector == gestaltSoundAttr && ROMlib_PretendSound == soundoff)
        selector = 0;

    *responsep = 0; /* better safe than sorry */

    if(gestalt_value_t *v = searchlist ? find_value(selector) : nullptr)
    {
        *responsep = v->value;
        retval = noErr;
    }
    else if(searchlist && (gp = find_selector_on_list(selector)))
        retval = gp->selectorFunction(selector, responsep);
    else
    {
        gestaltentry_t *gep;

        gep = find_selector_in_table(selector, table, length);
        if(gep)
        {
            if(gep->value == UNKNOWN)
                retval = gestaltUnknownErr;
            else
            {
                retval = noErr;
                *responsep = gep->value;
            }
        }
    }

    /* Log the gestalt call if appropriate. */
    warning_trace_info("sel `%c%c%c%c'; rsp `%d'; retval `%d'",
                       (selector >> 24) & 0xFF,
                       (selector >> 16) & 0xFF,
                       (selector >> 8) & 0xFF,
                       (selector)&0xFF,
                       toHost(*responsep),
                       retval);

    return retval;
}

/*
 *  This is for gestalt entries that are hard-wired via configuration
 *  files.  They can't be altered by ReplaceGestalt.
 */

typedef struct
{
    OSType selector;
    OSErr retval;
    GUEST<uint32_t> value;
} gestalt_list_entry_t;

static gestalt_list_entry_t *gestalt_listp = nullptr;
static size_t listp_size = 0;

void
Executor::ROMlib_clear_gestalt_list(void)
{
    free(gestalt_listp);
    gestalt_listp = nullptr;
    listp_size = 0;
}

void
Executor::ROMlib_add_to_gestalt_list(OSType selector, OSErr retval, uint32_t new_value)
{
    decltype(gestalt_listp) new_listp;

    new_listp = (decltype(gestalt_listp))realloc(gestalt_listp, listp_size + sizeof *gestalt_listp);
    if(!new_listp)
        warning_unexpected("out of memory");
    else
    {
        decltype(gestalt_listp) entryp;

        gestalt_listp = new_listp;
        entryp = (decltype(entryp))((char *)gestalt_listp + listp_size);
        entryp->selector = selector;
        entryp->retval = retval;
        entryp->value = new_value;
        listp_size += sizeof *gestalt_listp;
    }
}

OSErr Executor::C_Gestalt(OSType selector, GUEST<LONGINT> *responsep)
{
    warning_trace_info("IN: sel `%c%c%c%c'",
                       (selector >> 24) & 0xFF,
                       (selector >> 16) & 0xFF,
                       (selector >> 8) & 0xFF,
                       (selector)&0xFF);

    /* MacPhoenix: no response wanted (REALbasic's runtime, GameBox
       Classic, asks so): a Mac writes it at 0, harmless there */
    static GUEST<LONGINT> unwanted;
    if(!responsep)
        responsep = &unwanted;

    if(selector == "otan"_4 || selector == "otvr"_4)
    {
        /* MacPhoenix: Open Transport, native (opentransport/ot.cpp). */
        int32_t v;
        if(ROMlib_ot_gestalt(selector, &v))
        {
            *responsep = v;
            return noErr;
        }
    }

    {
        gestalt_list_entry_t *p, *ep;

        for(p = gestalt_listp, ep = (decltype(ep))((char *)p + listp_size);
            p != ep && p->selector != selector;
            ++p)
            ;
        if(p != ep)
        {
            *responsep = p->value;
            return p->retval;
        }
    }

    return gestalt_helper(selector, responsep, true, gtable, std::size(gtable));
}

OSErr Executor::C_GestaltTablesOnly(OSType selector,
                                       GUEST<LONGINT> *responsep)
{
    return gestalt_helper(selector, responsep, false, gtable, std::size(gtable));
}
PASCAL_FUNCTION_PTR(GestaltTablesOnly);

static Boolean
syszone_p(ProcPtr p)
{
    THz syszone;

    syszone = LM(SysZone);
    return ((uintptr_t)p >= (uintptr_t)&syszone->heapData
            && (uintptr_t)p < (uintptr_t)syszone->bkLim);
}

static OSErr
new_link(OSType selector, SelectorFunctionUPP selFunc)
{
    OSErr retval;

    if(!syszone_p((ProcPtr)selFunc))
        retval = gestaltLocationErr;
    else
    {
        TheZoneGuard guard(LM(SysZone));
        gestalt_link_t *gp;

        gp = (gestalt_link_t *)NewPtr(sizeof(*gp));
        if(!gp)
            retval = memFullErr;
        else
        {
            retval = noErr;
            gp->selector = selector;
            gp->selectorFunction = selFunc;
            gp->next = gestalt_head;
            gestalt_head = gp;
        }
    }
    return retval;
}

/* Whether Gestalt knows selector at all: a value, a function, a table
   entry or a configured override. */
static bool selector_defined(OSType selector)
{
    if(find_value(selector) || find_selector_on_list(selector)
       || find_selector_in_table(selector, gtable, std::size(gtable)))
        return true;
    gestalt_list_entry_t *p, *ep;
    for(p = gestalt_listp, ep = (decltype(ep))((char *)p + listp_size);
        p != ep; ++p)
        if(p->selector == selector)
            return true;
    return false;
}

OSErr Executor::C_NewGestalt(OSType selector, SelectorFunctionUPP selFunc)
{
    OSErr retval;

    if(selector_defined(selector))
        retval = gestaltDupSelectorErr;
    else
        retval = new_link(selector, selFunc);
    return retval;
}

OSErr Executor::C_NewGestaltValue(OSType selector, int32_t newValue)
{
    if(selector_defined(selector))
        return gestaltDupSelectorErr;
    gestalt_values.push_back({ selector, newValue });
    return noErr;
}

OSErr Executor::C_ReplaceGestaltValue(OSType selector, int32_t replacementValue)
{
    if(!selector_defined(selector))
        return gestaltUndefSelectorErr;
    if(gestalt_value_t *v = find_value(selector))
        v->value = replacementValue;
    else
        gestalt_values.push_back({ selector, replacementValue });
    return noErr;
}

OSErr Executor::C_SetGestaltValue(OSType selector, int32_t newValue)
{
    if(gestalt_value_t *v = find_value(selector))
        v->value = newValue;
    else
        gestalt_values.push_back({ selector, newValue });
    return noErr;
}

OSErr Executor::C_DeleteGestaltValue(OSType selector)
{
    for(auto it = gestalt_values.begin(); it != gestalt_values.end(); ++it)
        if(it->selector == selector)
        {
            gestalt_values.erase(it);
            return noErr;
        }
    return gestaltUndefSelectorErr;
}

OSErr Executor::C_ReplaceGestalt(OSType selector, SelectorFunctionUPP selFunc,
                                  GUEST<SelectorFunctionUPP> *oldSelFuncp)
{
    OSErr retval;
    gestalt_link_t *gp;

    gp = find_selector_on_list(selector);
    if(gp)
    {
        if(syszone_p((ProcPtr)selFunc))
        {
            *oldSelFuncp = gp->selectorFunction;
            gp->selectorFunction = selFunc;
            retval = noErr;
        }
        else
            retval = gestaltLocationErr;
    }
    else
    {
        gestaltentry_t *gep;

        gep = find_selector_in_table(selector, gtable, std::size(gtable));
        if(!gep)
            retval = gestaltUndefSelectorErr;
        else
        {
            *oldSelFuncp = &GestaltTablesOnly;
            retval = new_link(selector, selFunc);
        }
    }
    return retval;
}

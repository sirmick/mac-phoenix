/* Copyright 1986, 1989, 1990, 1995 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

#include <base/common.h>
#include <osevent/osevent.h>

#include <AppleEvents.h>
#include <MemoryMgr.h>
#include <SegmentLdr.h>

#include <error/system_error.h>
#include <mman/mman.h>
#include "apple_events.h"
#include <base/functions.impl.h>

using namespace Executor;

/* MacPhoenix: Executor's own handler tables. ExpandMem's Apple event
   fields (+$154 and +$17C) belong to the guest's Apple Event Manager:
   AppleScript installs Apple's PACK 8, which keeps its own (differently
   laid out) tables there and loops forever on Executor's. */
static AE_info_t *ae_private;

AE_info_t *Executor::ROMlib_ae_private()
{
    return ae_private;
}

inline AE_zone_tables_h get_zone_tables(bool system_p)
{
    auto info = ae_private;
    return system_p ? info->system_zone_tables : info->appl_zone_tables;
}
#define hdlr_table(system_p, class) (*get_zone_tables(system_p))->class##_hdlr_table

void Executor::AE_init(void)
{
    AE_info_t *info;
    OSErr err;

    /* ExpandMem, as a real 7.5.5 boot has it: version $0144, 648 bytes. */
    enum { expandmem_size = 0x288 };
    static_assert(sizeof(AE_info_t) <= expandmem_size);
    AE_info_t *em = (AE_info_t *)NewPtrSysClear(expandmem_size);
    *(GUEST<uint16_t> *)em = 0x0144;
    *(GUEST<uint32_t> *)((char *)em + 2) = expandmem_size;
    em->sys_heap_reserve = 0x10000;
    /* MacPhoenix: ExpandMem's key cache, as the Script Manager sets it. */
    em->emKeyCache = ROMlib_kchr_ptr();
    LM(ExpandMem) = em;

    info = (AE_info_t *)NewPtrSysClear(sizeof *info);

    TheZoneGuard guard(LM(SysZone));

    AE_zone_tables_h zone_tables;

    zone_tables
        = (AE_zone_tables_h)NewHandleClear(sizeof(AE_zone_tables_t));

    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->event_hdlr_table);
    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->coercion_hdlr_table);
    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->special_hdlr_table);
    info->system_zone_tables = zone_tables;
    ae_private = info;
}

void Executor::AE_reinit(void)
{
    AE_info_t *info;
    OSErr err;

    info = ae_private;

    TheZoneGuard guard(LM(ApplZone));

    AE_zone_tables_h zone_tables;

    zone_tables
        = (AE_zone_tables_h)NewHandleClear(sizeof(AE_zone_tables_t));

    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->event_hdlr_table);
    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->coercion_hdlr_table);
    err = _AE_hdlr_table_alloc(16, 0x80008, 0,
                               /* #### */
                               false,
                               &(*zone_tables)->special_hdlr_table);
    info->appl_zone_tables = zone_tables;
}

/* MacPhoenix: an entry's value size (_AE_hdlr_table_alloc's) */
static int32_t value_size(AE_hdlr_table_h table)
{
    int32_t sizes = (*table)->pad_2[0];
    return sizes ? (uint32_t)sizes >> 16 : sizeof(AE_hdlr_t);
}

static OSErr
hdlr_table_elt(AE_hdlr_table_h table,
               AE_hdlr_selector_t *selector, AE_hdlr_t *hdlr,
               bool create_p,
               AE_hdlr_table_elt_t **retval)
{
    AE_hdlr_table_elt_t *elts, *elt;
    int32_t n_elts, elt_index;

    elts = AE_TABLE_ELTS(table);
    n_elts = AE_TABLE_N_ELTS(table);

    for(elt_index = 0; elt_index < n_elts; elt_index++)
    {
        elt = &elts[elt_index];

        if((hdlr == nullptr
            || hdlr->fn == elt->hdlr.fn)
           && elt->selector.sel0 == selector->sel0
           && elt->selector.sel1 == selector->sel1)
        {
            *retval = elt;
            AE_RETURN_ERROR(noErr);
        }
    }

    if(create_p)
    {
        n_elts++;

        /* AE_hdlr_table_alloc's capacity argument reserves room up front
           (HyperCard preallocates for 175/105 handlers); only grow the
           handle once the reservation is used up. */
        int32_t n_bytes = sizeof(AE_hdlr_table_t) + n_elts * sizeof(AE_hdlr_table_elt_t);
        if(n_bytes > AE_TABLE_N_ALLOCATED_BYTES(table))
        {
            SetHandleSize((Handle)table, n_bytes);

            if(LM(MemErr) != noErr)
                AE_RETURN_ERROR(LM(MemErr));

            AE_TABLE_N_ALLOCATED_BYTES(table) = n_bytes;
        }

        AE_TABLE_N_ELTS(table) = n_elts;

        elts = AE_TABLE_ELTS(table);
        elt = &elts[n_elts - 1];

        elt->pad_1 = -1;
        elt->selector = *selector;
        elt->pad_2 = -1;

        *retval = elt;
        AE_RETURN_ERROR(noErr);
    }

    AE_RETURN_ERROR(errAEHandlerNotFound);
}

OSErr Executor::C__AE_hdlr_table_alloc(int32_t n_elts, int32_t unknown_2,
                                       int32_t unknown_3, int8_t unknown_p,
                                       GUEST<AE_hdlr_table_h> *table_return)
{
    AE_hdlr_table_h table;

    /* MacPhoenix: unknown_2 is the entries' sizes, value << 16 | key: the
       handler tables' are 8 and 8 (class and ID; handler and refcon); 8.6's
       AppleScript INIT asks 12-byte values (and unknown_p 1). An entry
       holds a key of up to 8 bytes and a value of up to 12. */
    int32_t key_size = unknown_2 & 0xFFFF, value_size = (uint32_t)unknown_2 >> 16;
    if(key_size == 0 || key_size > 8 || value_size == 0 || value_size > 12 || unknown_3 != 0)
    {
        fprintf(stderr, "[Executor] _AE_hdlr_table_alloc: entries of %d-byte keys and %d-byte values, "
                        "unknown_3 %d: answered paramErr\n", key_size, value_size, unknown_3);
        AE_RETURN_ERROR(paramErr);
    }

    /* #### unknown_p is currently ignored */

    /* n_elts is the initial capacity to reserve, not an element count
       (the table starts out empty either way): the ROM always passes 16,
       HyperCard 2.4.1 preallocates room for 175 and 105 handlers so its
       many AE_hdlr_install calls don't grow the handle one element at a
       time. hdlr_table_elt() below only resizes once this reservation
       is used up. */
    int32_t n_bytes = sizeof(AE_hdlr_table_t) + n_elts * sizeof(AE_hdlr_table_elt_t);
    table = (AE_hdlr_table_h)NewHandleClear(n_bytes);
    if(LM(MemErr) != noErr)
        AE_RETURN_ERROR(LM(MemErr));

    AE_TABLE_N_ALLOCATED_BYTES(table) = n_bytes;
    AE_TABLE_N_ELTS(table) = 0;
    (*table)->pad_2[0] = unknown_2;

    *table_return = table;
    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C__AE_hdlr_delete(AE_hdlr_table_h table, int32_t unknown_1,
                                  AE_hdlr_selector_t *selector)
{
    AE_hdlr_table_elt_t *elt, *elts;
    int n_elts, elt_offset;
    OSErr err;

    gui_assert(unknown_1 == 0);

    err = hdlr_table_elt(table, selector, nullptr, false, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    elts = AE_TABLE_ELTS(table);
    n_elts = AE_TABLE_N_ELTS(table);
    elt_offset = elt - elts;

    memmove(&elts[elt_offset], &elts[elt_offset + 1],
            (n_elts - elt_offset - 1) * sizeof *elts);

    AE_TABLE_N_ELTS(table) = n_elts - 1;

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C__AE_hdlr_lookup(AE_hdlr_table_h table, int32_t unknown_1,
                                  AE_hdlr_selector_t *selector,
                                  AE_hdlr_t *hdlr_return)
{
    AE_hdlr_table_elt_t *elt;
    OSErr err;

    gui_assert(unknown_1 == 0);

    err = hdlr_table_elt(table, selector, nullptr, false, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    memcpy(hdlr_return, &elt->hdlr, value_size(table));
    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C__AE_hdlr_install(AE_hdlr_table_h table, int32_t unknown_1,
                                   AE_hdlr_selector_t *selector,
                                   AE_hdlr_t *hdlr)
{
    AE_hdlr_table_elt_t *elt;
    OSErr err;

    gui_assert(unknown_1 == 0);

    /* MacPhoenix: a table of other values (AppleScript's): the key's entry,
       whatever its value */
    bool handlers = value_size(table) == sizeof(AE_hdlr_t);
    err = hdlr_table_elt(table, selector, handlers ? hdlr : nullptr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    memcpy(&elt->hdlr, hdlr, value_size(table));
    AE_RETURN_ERROR(noErr);
}

/* MacPhoenix: $0830, the key's entry set whatever its value (HyperCard's
   own tables on 8.6) */
OSErr Executor::C__AE_hdlr_set(AE_hdlr_table_h table, int32_t unknown_1,
                               AE_hdlr_selector_t *selector,
                               AE_hdlr_t *hdlr)
{
    AE_hdlr_table_elt_t *elt;
    OSErr err;

    gui_assert(unknown_1 == 0);

    err = hdlr_table_elt(table, selector, nullptr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    memcpy(&elt->hdlr, hdlr, value_size(table));
    AE_RETURN_ERROR(noErr);
}

bool Executor::application_accepts_open_app_aevt_p;

OSErr Executor::C_AEInstallEventHandler(AEEventClass event_class,
                                        AEEventID event_id,
                                        AEEventHandlerUPP hdlr_fn,
                                        int32_t refcon,
                                        Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    AE_hdlr_t hdlr;
    OSErr err;

    if(!hdlr_fn)
        AE_RETURN_ERROR(paramErr);

    table = hdlr_table(system_handler_p, event);

    selector.sel0 = event_class;
    selector.sel1 = event_id;

    hdlr.fn = (void *)hdlr_fn;
    hdlr.refcon = refcon;

    err = hdlr_table_elt(table, &selector, &hdlr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    elt->hdlr = hdlr;

    /* hack because various applications complain if they get sent
     an open application event and don't have a handler for it */
    application_accepts_open_app_aevt_p = true;

    AE_RETURN_ERROR(noErr);
}

/* event handler functions */

static void
dummy(void)
{
}

OSErr Executor::C_AEGetEventHandler(AEEventClass event_class,
                                    AEEventID event_id,
                                    GUEST<AEEventHandlerUPP> *hdlr,
                                    GUEST<int32_t> *refcon,
                                    Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    OSErr err;

    /* MacPhoenix: upstream put up an alert for the 'go b'/'ears' probe
       (Disk Copy 6.3.3 makes it on launch, and goes on fine when the
       answer is errAEHandlerNotFound, as a real System gives). */
    table = hdlr_table(system_handler_p, event);

    selector.sel0 = event_class;
    selector.sel1 = event_id;

    err = hdlr_table_elt(table, &selector, nullptr, false, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    *hdlr = guest_cast<AEEventHandlerUPP>(elt->hdlr.fn);
    *refcon = elt->hdlr.refcon;

    /* hack because various applications complain if they get sent
     an open application event and don't have a handler for it */
    application_accepts_open_app_aevt_p = true;

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AERemoveEventHandler(AEEventClass event_class,
                                       AEEventID event_id,
                                       AEEventHandlerUPP hdlr,
                                       Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_selector_t selector;

    table = hdlr_table(system_handler_p, event);

    selector.sel0 = event_class;
    selector.sel1 = event_id;

    /* #### fail if `hdlr' is not the currently installed handler? */
    AE_RETURN_ERROR(_AE_hdlr_delete(table, 0, &selector));
}

/* coercion handler functions */

OSErr Executor::C_AEInstallCoercionHandler(
    DescType from_type, DescType to_type, AECoerceDescUPP hdlr_fn,
    int32_t refcon, Boolean from_type_is_desc_p, Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    AE_hdlr_t hdlr;
    OSErr err;

    if(hdlr_fn == nullptr)
        AE_RETURN_ERROR(paramErr);

    table = hdlr_table(system_handler_p, coercion);

    selector.sel0 = from_type;
    selector.sel1 = to_type;

    hdlr.fn = (void *)hdlr_fn;
    hdlr.refcon = refcon;

    /* MacPhoenix: the same pair again replaces the entry (another
       handler was added after it and never found) */
    err = hdlr_table_elt(table, &selector, nullptr, false, &elt);
    if(err != noErr)
        err = hdlr_table_elt(table, &selector, &hdlr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    elt->hdlr = hdlr;

    /* MacPhoenix: whether the handler takes a descriptor, in the entry's
       spare long (AECoerceDesc read an unset flag and called handlers
       either way) */
    elt->pad_2 = from_type_is_desc_p ? 1 : 0;

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AEGetCoercionHandler(DescType from_type, DescType to_type,
                                       GUEST<AECoerceDescUPP> *hdlr_out,
                                       GUEST<int32_t> *refcon_out,
                                       GUEST<Boolean> *from_type_is_desc_p_out,
                                       Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    OSErr err;

    table = hdlr_table(system_handler_p, coercion);

    selector.sel0 = from_type;
    selector.sel1 = to_type;

    err = hdlr_table_elt(table, &selector, nullptr, false, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    *hdlr_out = guest_cast<AECoerceDescUPP>(elt->hdlr.fn);
    *refcon_out = elt->hdlr.refcon;

    if(from_type_is_desc_p_out)
        *from_type_is_desc_p_out = elt->pad_2 == 1;

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AERemoveCoercionHandler(
    DescType from_type, DescType to_type, AECoerceDescUPP hdlr,
    Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_selector_t selector;

    table = hdlr_table(system_handler_p, coercion);

    selector.sel0 = from_type;
    selector.sel1 = to_type;

    /* #### fail if `hdlr' is not the currently installed handler? */
    AE_RETURN_ERROR(_AE_hdlr_delete(table, 0, &selector));
}

/* special handler functions */

#define k_special_sel1 ("\000\000\000\000"_4)

OSErr Executor::C_AEInstallSpecialHandler(
    AEKeyword function_class, AEEventHandlerUPP hdlr_fn,
    Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    AE_hdlr_t hdlr;
    OSErr err;

    if(hdlr_fn == nullptr)
        AE_RETURN_ERROR(paramErr);

    table = hdlr_table(system_handler_p, special);

    selector.sel0 = function_class;
    selector.sel1 = k_special_sel1;

    hdlr.fn = (void *)hdlr_fn;
    hdlr.refcon = -1;

    err = hdlr_table_elt(table, &selector, &hdlr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    elt->hdlr = hdlr;

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AEGetSpecialHandler(AEKeyword function_class,
                                      GUEST<AEEventHandlerUPP> *hdlr_out,
                                      Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_table_elt_t *elt;
    AE_hdlr_selector_t selector;
    OSErr err;

    table = hdlr_table(system_handler_p, special);

    selector.sel0 = function_class;
    selector.sel1 = k_special_sel1;

    err = hdlr_table_elt(table, &selector, nullptr, false, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);

    /* warning: `elt' is a pointer into an unlocked handle */
    *hdlr_out = guest_cast<AEEventHandlerUPP>(elt->hdlr.fn);

    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AERemoveSpecialHandler(
    AEKeyword function_class, AEEventHandlerUPP hdlr,
    Boolean system_handler_p)
{
    AE_hdlr_table_h table;
    AE_hdlr_selector_t selector;

    table = hdlr_table(system_handler_p, special);

    selector.sel0 = function_class;
    selector.sel1 = k_special_sel1;

    /* #### fail if `hdlr' is not the currently installed handler? */
    AE_RETURN_ERROR(_AE_hdlr_delete(table, 0, &selector));
}

/* MacPhoenix: the Object Support Library's accessor table and callbacks,
   as 8.6's ObjectSupportLib keeps them (difftest aevt, G3). An accessor
   is found by desired class and container type, wildcards allowed;
   AECallObjectAccessor takes the container type from the container token
   (its containerClass argument goes to the accessor as it is) and tries
   the exact entry, then the class with any container, any class in the
   container, then any in any. AEGetObjectAccessor and removing take the
   exact entry. BBEdit Lite 6.1's 'crel' handler looks up the accessors
   it installed. */

static AE_hdlr_table_h object_accessor_table(bool system_p, bool create_p)
{
    AE_zone_tables_h zone_tables = get_zone_tables(system_p);
    AE_hdlr_table_h table = (*zone_tables)->object_accessor_table;
    if(!table && create_p)
    {
        TheZoneGuard guard(system_p ? LM(SysZone) : LM(ApplZone));
        GUEST<AE_hdlr_table_h> table_s;
        if(_AE_hdlr_table_alloc(16, 0x80008, 0, false, &table_s) == noErr)
        {
            table = table_s;
            (*get_zone_tables(system_p))->object_accessor_table = table;
        }
    }
    return table;
}

OSErr Executor::C_AEInstallObjectAccessor(DescType desiredClass, DescType containerType,
                                          ProcPtr theAccessor, LONGINT refcon,
                                          Boolean isSysHandler)
{
    if(!theAccessor)
        AE_RETURN_ERROR(paramErr);
    AE_hdlr_table_h table = object_accessor_table(isSysHandler, true);
    if(!table)
        AE_RETURN_ERROR(memFullErr);
    AE_hdlr_selector_t selector;
    selector.sel0 = desiredClass;
    selector.sel1 = containerType;
    AE_hdlr_t hdlr;
    hdlr.fn = (void *)theAccessor;
    hdlr.refcon = refcon;
    AE_hdlr_table_elt_t *elt;
    /* the same pair again replaces the entry */
    OSErr err = hdlr_table_elt(table, &selector, nullptr, false, &elt);
    if(err != noErr)
        err = hdlr_table_elt(table, &selector, &hdlr, true, &elt);
    if(err != noErr)
        AE_RETURN_ERROR(err);
    elt->hdlr = hdlr;
    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AEGetObjectAccessor(DescType desiredClass, DescType containerType,
                                      GUEST<ProcPtr> *theAccessor,
                                      GUEST<LONGINT> *accessorRefcon, Boolean isSysHandler)
{
    AE_hdlr_table_h table = object_accessor_table(isSysHandler, false);
    AE_hdlr_selector_t selector;
    selector.sel0 = desiredClass;
    selector.sel1 = containerType;
    AE_hdlr_table_elt_t *elt;
    if(!table || hdlr_table_elt(table, &selector, nullptr, false, &elt) != noErr)
        AE_RETURN_ERROR(errAEAccessorNotFound);
    *theAccessor = guest_cast<ProcPtr>(elt->hdlr.fn);
    *accessorRefcon = elt->hdlr.refcon;
    AE_RETURN_ERROR(noErr);
}

OSErr Executor::C_AERemoveObjectAccessor(DescType desiredClass, DescType containerType,
                                         ProcPtr theAccessor, Boolean isSysHandler)
{
    AE_hdlr_table_h table = object_accessor_table(isSysHandler, false);
    AE_hdlr_selector_t selector;
    selector.sel0 = desiredClass;
    selector.sel1 = containerType;
    AE_hdlr_t hdlr;
    hdlr.fn = (void *)theAccessor;
    hdlr.refcon = 0;
    AE_hdlr_table_elt_t *elt;
    if(!table || hdlr_table_elt(table, &selector, &hdlr, false, &elt) != noErr)
        AE_RETURN_ERROR(errAEAccessorNotFound);
    AE_RETURN_ERROR(_AE_hdlr_delete(table, 0, &selector));
}

OSErr Executor::C_AECallObjectAccessor(DescType desiredClass, AEDesc *containerToken,
                                       DescType containerClass, DescType keyForm,
                                       AEDesc *keyData, AEDesc *theToken)
{
    DescType container_type = containerToken ? (DescType)DESC_TYPE(containerToken) : typeNull;
    const DescType classes[] = { desiredClass, desiredClass, typeWildCard, typeWildCard };
    const DescType containers[] = { container_type, typeWildCard, container_type, typeWildCard };
    for(bool system_p : { false, true })
    {
        AE_hdlr_table_h table = object_accessor_table(system_p, false);
        if(!table)
            continue;
        for(int i = 0; i < 4; i++)
        {
            AE_hdlr_selector_t selector;
            selector.sel0 = classes[i];
            selector.sel1 = containers[i];
            AE_hdlr_table_elt_t *elt;
            if(hdlr_table_elt(table, &selector, nullptr, false, &elt) != noErr)
                continue;
            AEObjectAccessorUPP accessor = guest_cast<AEObjectAccessorUPP>(elt->hdlr.fn);
            int32_t refcon = elt->hdlr.refcon;
            AE_RETURN_ERROR(accessor(desiredClass, containerToken, containerClass, keyForm,
                                     keyData, theToken, refcon));
        }
    }
    AE_RETURN_ERROR(errAEAccessorNotFound);
}

/* the callbacks: compare, count, dispose token, get mark token, mark,
   adjust marks, get error descriptor (nil: none) */
enum { kDisposeTokenCallback = 2, kObjectCallbacks = 7 };

OSErr Executor::C_AESetObjectCallbacks(ProcPtr myCompareProc, ProcPtr myCountProc,
                                       ProcPtr myDisposeTokenProc, ProcPtr myGetMarkTokenProc,
                                       ProcPtr myMarkProc, ProcPtr myAdjustMarksProc,
                                       ProcPtr myGetErrDescProc)
{
    AE_zone_tables_h zone_tables = get_zone_tables(false);
    Handle h = (*zone_tables)->object_callbacks;
    if(!h)
    {
        TheZoneGuard guard(LM(ApplZone));
        h = NewHandleClear(kObjectCallbacks * sizeof(GUEST<ProcPtr>));
        if(!h)
            AE_RETURN_ERROR(memFullErr);
        (*get_zone_tables(false))->object_callbacks = h;
    }
    const ProcPtr procs[kObjectCallbacks] = { myCompareProc, myCountProc, myDisposeTokenProc,
                                              myGetMarkTokenProc, myMarkProc, myAdjustMarksProc,
                                              myGetErrDescProc };
    GUEST<ProcPtr> *slots = (GUEST<ProcPtr> *)*h;
    for(int i = 0; i < kObjectCallbacks; i++)
        slots[i] = procs[i];
    AE_RETURN_ERROR(noErr);
}

/* AEResolve (Inside Macintosh: Interapplication Communication, "Resolving
   and Creating Object Specifier Records"): an object specifier ('obj ',
   a record of desired class 'want', container 'from', key form 'form' and
   key data 'seld') resolved from the outside in: the container first (a
   null descriptor is the application: a typeNull token of class typeNull),
   then the accessor for the desired class in a container of the container
   token's type (AECallObjectAccessor's search), called with the key; the
   container's token disposed of once used. A container token that is a
   list (every window's ...) gets the accessor called for each of its items
   and the tokens made a list. Not done: whose clauses resolved here
   (formTest and formWhose, kAEIDoWhose: the key goes to the accessor as
   it is, as for an application doing its own) and the marking callbacks. */
static OSErr resolve(AEDesc *spec, INTEGER flags, AEDesc *token, DescType *token_class);

static OSErr call_accessor(DescType want, AEDesc *container, DescType container_class,
                           DescType form, AEDesc *seld, AEDesc *token)
{
    if(DESC_TYPE(container) != typeAEList)
        return C_AECallObjectAccessor(want, container, container_class, form, seld, token);

    GUEST<int32_t> n;
    OSErr err = AECountItems((GUEST<AEDescList> *)container, &n);
    if(err != noErr)
        return err;
    err = AECreateList(nullptr, 0, false, (GUEST<AEDescList> *)token);
    if(err != noErr)
        return err;
    AEDesc *item = (AEDesc *)alloca(sizeof *item);
    AEDesc *item_token = (AEDesc *)alloca(sizeof *item_token);
    GUEST<AEKeyword> keyword;
    for(int32_t i = 1; i <= n && err == noErr; i++)
    {
        err = AEGetNthDesc((GUEST<AEDescList> *)container, i, typeWildCard, &keyword, item);
        if(err != noErr)
            break;
        err = C_AECallObjectAccessor(want, item, container_class, form, seld, item_token);
        AEDisposeDesc(item);
        if(err == noErr)
        {
            err = AEPutDesc((GUEST<AEDescList> *)token, 0, item_token);
            AEDisposeDesc(item_token);
        }
    }
    if(err != noErr)
    {
        AEDisposeDesc(token);
        token->descriptorType = typeNull;
        token->dataHandle = nullptr;
    }
    return err;
}

static OSErr resolve(AEDesc *spec, INTEGER flags, AEDesc *token, DescType *token_class)
{
    token->descriptorType = typeNull;
    token->dataHandle = nullptr;
    *token_class = typeNull;
    if(DESC_TYPE(spec) == typeNull)
        return noErr;
    if(DESC_TYPE(spec) != typeObjectSpecifier)
        return errAENotAnObjSpec;

    /* its data is a record's (AECoerceDesc of a record to 'obj '): with
       the record header (a list's 24 bytes, 'reco' at +12), or, a
       specifier taken out of another one ('from'), as a record is kept
       inside an aggregate: from the count on, the header's first 16 bytes
       not there (MacPerl's, built by Apple's code): put back */
    AERecord *rec = (AERecord *)alloca(sizeof *rec);
    OSErr err = AEDuplicateDesc(spec, rec);
    if(err != noErr)
        return err;
    rec->descriptorType = typeAERecord;
    Handle h = DESC_DATA(rec);
    Size n = h ? GetHandleSize(h) : 0;
    if(n < 8)
    {
        AEDisposeDesc(rec);
        return errAENotAnObjSpec;
    }
    if(n < 0x18 || ((GUEST<uint32_t> *)*h)[3] != typeAERecord)
    {
        SetHandleSize(h, n + 16);
        if(LM(MemErr) != noErr)
        {
            AEDisposeDesc(rec);
            return LM(MemErr);
        }
        memmove(*h + 16, *h, n);
        GUEST<uint32_t> *words = (GUEST<uint32_t> *)*h;
        words[0] = 0;
        words[1] = 0;
        words[2] = 0x18;
        words[3] = typeAERecord;
    }
    GUEST<DescType> want, form, type;
    GUEST<Size> size;
    AEDesc *from = (AEDesc *)alloca(sizeof *from);
    AEDesc *seld = (AEDesc *)alloca(sizeof *seld);
    from->descriptorType = typeNull;
    from->dataHandle = nullptr;
    seld->descriptorType = typeNull;
    seld->dataHandle = nullptr;
    err = AEGetParamPtr(rec, keyAEDesiredClass, typeType, &type, &want, sizeof want, &size);
    if(err == noErr)
        err = AEGetParamPtr(rec, keyAEKeyForm, typeEnumerated, &type, &form, sizeof form, &size);
    if(err == noErr)
        err = AEGetParamDesc(rec, keyAEKeyData, typeWildCard, seld);
    if(err == noErr && AEGetParamDesc(rec, keyAEContainer, typeWildCard, from) != noErr)
    {
        from->descriptorType = typeNull;      /* none: the application */
        from->dataHandle = nullptr;
    }
    AEDisposeDesc(rec);
    if(err != noErr)
    {
        AEDisposeDesc(seld);
        return errAENotAnObjSpec;
    }

    AEDesc *container = (AEDesc *)alloca(sizeof *container);
    DescType container_class;
    err = resolve(from, flags, container, &container_class);
    AEDisposeDesc(from);
    if(err == noErr)
    {
        err = call_accessor(want, container, container_class, form, seld, token);
        if(DESC_TYPE(container) != typeNull)
            AEDisposeToken(container);
    }
    AEDisposeDesc(seld);
    if(err == noErr)
        *token_class = want;
    return err;
}

OSErr Executor::C_AEResolve(AEDesc *objectSpecifier, INTEGER callbackFlags,
                             AEDesc *theToken)
{
    DescType token_class;
    AE_RETURN_ERROR(resolve(objectSpecifier, callbackFlags, theToken, &token_class));
}

/* The application's dispose callback if it set one, else AEDisposeDesc. */
OSErr Executor::C_AEDisposeToken(AEDesc *theToken)
{
    Handle h = (*get_zone_tables(false))->object_callbacks;
    ProcPtr dispose = h ? (ProcPtr)((GUEST<ProcPtr> *)*h)[kDisposeTokenCallback] : nullptr;
    if(dispose)
    {
        AEDisposeTokenUPP proc = guest_cast<AEDisposeTokenUPP>((void *)dispose);
        AE_RETURN_ERROR(proc(theToken));
    }
    AE_RETURN_ERROR(AEDisposeDesc(theToken));
}

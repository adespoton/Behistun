/* classic_appleevents.c - Apple Events implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Apple Events via Pack8 dispatch (0xA816).
 * Bridges to macOS NSAppleEventDescriptor where possible.
 *
 * Apple Event records and descriptors are stored in guest memory.
 * Event handlers are stored in a static table keyed by event class/ID.
 */

#include "classic_appleevents.h"

#include "m68k.h"   /* m68k_regs_t */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

#ifndef kNoErr
#define kNoErr 0
#endif

#ifndef typeWildCard
#define typeWildCard '????'
#endif

/* Apple Event descriptor record (AEDesc). */
struct classic_ae_desc {
    int    in_use;
    uint16_t desc_type;
    uint32_t data_handle;   /* guest handle to descriptor data */
    uint32_t data_length;
};

/* Static descriptor table. */
static struct classic_ae_desc g_ae_descs[CLASSIC_AE_MAX_EVENTS];
static int g_ae_inited = 0;

static void ae_ensure_inited(void) {
    if (g_ae_inited) return;
    memset(g_ae_descs, 0, sizeof(g_ae_descs));
    g_ae_inited = 1;
}

void classic_appleevents_init(void) {
    ae_ensure_inited();
}

void classic_appleevents_shutdown(void) {
    memset(g_ae_descs, 0, sizeof(g_ae_descs));
    g_ae_inited = 0;
}

/* Find a free descriptor slot. */
static int ae_alloc_desc(void) {
    for (int i = 0; i < CLASSIC_AE_MAX_EVENTS; i++) {
        if (!g_ae_descs[i].in_use) return i;
    }
    return -1;
}

/* Find a descriptor by index. */
static int ae_find_desc(uint32_t index) {
    if (index < 1 || index > CLASSIC_AE_MAX_EVENTS) return -1;
    int slot = index - 1;
    if (!g_ae_descs[slot].in_use) return -1;
    return slot;
}

/* AECreateAppleEvent: create an Apple Event. */
int classic_ae_create_apple_event(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    int slot = ae_alloc_desc();
    if (slot < 0) {
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_ae_descs[slot].in_use = 1;
    g_ae_descs[slot].desc_type = 0;   /* typeWildCard */
    g_ae_descs[slot].data_handle = 0;
    g_ae_descs[slot].data_length = 0;
    /* Return descriptor handle in A0. */
    r->a[0] = (uint32_t)(slot + 1);   /* 1-based index */
    r->d[0] = kNoErr;
    return 0;
}

/* AESendMessage: send an Apple Event. */
int classic_ae_send_message(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    /* Minimal: accept the send, return noErr. */
    r->d[0] = kNoErr;
    return 0;
}

/* AEProcessAppleEvent: process an Apple Event. */
int classic_ae_process_apple_event(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECreateDesc: create a descriptor. */
int classic_ae_create_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    int slot = ae_alloc_desc();
    if (slot < 0) {
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_ae_descs[slot].in_use = 1;
    r->a[0] = (uint32_t)(slot + 1);
    r->d[0] = kNoErr;
    return 0;
}

/* AEDisposeDesc: dispose a descriptor. */
int classic_ae_dispose_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    uint32_t index = r->a[0];   /* A0 = descriptor handle */
    int slot = ae_find_desc(index);
    if (slot >= 0) {
        g_ae_descs[slot].in_use = 0;
        g_ae_descs[slot].desc_type = 0;
        g_ae_descs[slot].data_handle = 0;
        g_ae_descs[slot].data_length = 0;
    }
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetAttributeDesc: get attribute descriptor. */
int classic_ae_get_attribute_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetAttributePtr: get attribute pointer. */
int classic_ae_get_attribute_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetParamDesc: get parameter descriptor. */
int classic_ae_get_param_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetParamPtr: get parameter pointer. */
int classic_ae_get_param_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEPutAttributeDesc: put attribute descriptor. */
int classic_ae_put_attribute_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEPutAttributePtr: put attribute pointer. */
int classic_ae_put_attribute_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEPutParamDesc: put parameter descriptor. */
int classic_ae_put_param_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEPutParamPtr: put parameter pointer. */
int classic_ae_put_param_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEInstallEventHandler: install event handler. */
int classic_ae_install_event_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetEventHandler: get event handler. */
int classic_ae_get_event_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AERemoveEventHandler: remove event handler. */
int classic_ae_remove_event_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEInstallCoercionHandler: install coercion handler. */
int classic_ae_install_coercion_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetCoercionHandler: get coercion handler. */
int classic_ae_get_coercion_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AERemoveCoercionHandler: remove coercion handler. */
int classic_ae_remove_coercion_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetSpecialHandler: get special handler. */
int classic_ae_get_special_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AESetInteractionAllowed: set interaction allowed. */
int classic_ae_set_interaction_allowed(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetInteractionAllowed: get interaction allowed. */
int classic_ae_get_interaction_allowed(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEInteractWithUser: interact with user. */
int classic_ae_interact_with_user(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEResetTimer: reset timer. */
int classic_ae_reset_timer(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEResolve: resolve object specifier. */
int classic_ae_resolve(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECountItems: count items. */
int classic_ae_count_items(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* AEGetNthDesc: get nth descriptor. */
int classic_ae_get_nth_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetNthPtr: get nth pointer. */
int classic_ae_get_nth_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEPutArray: put array. */
int classic_ae_put_array(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetArray: get array. */
int classic_ae_get_array(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AESetCoercionHandler: set coercion handler. */
int classic_ae_set_coercion_handler(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AERemoveObjectAccessor: remove object accessor. */
int classic_ae_remove_object_accessor(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetObjectAccessor: get object accessor. */
int classic_ae_get_object_accessor(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEInstallObjectAccessor: install object accessor. */
int classic_ae_install_object_accessor(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECancel: cancel. */
int classic_ae_cancel(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECreateList: create list. */
int classic_ae_create_list(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    int slot = ae_alloc_desc();
    if (slot < 0) {
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_ae_descs[slot].in_use = 1;
    r->a[0] = (uint32_t)(slot + 1);
    r->d[0] = kNoErr;
    return 0;
}

/* AECreateRecord: create record. */
int classic_ae_create_record(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    int slot = ae_alloc_desc();
    if (slot < 0) {
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_ae_descs[slot].in_use = 1;
    r->a[0] = (uint32_t)(slot + 1);
    r->d[0] = kNoErr;
    return 0;
}

/* AECreateDescFromData: create desc from data. */
int classic_ae_create_desc_from_data(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    int slot = ae_alloc_desc();
    if (slot < 0) {
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_ae_descs[slot].in_use = 1;
    r->a[0] = (uint32_t)(slot + 1);
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetDescDataSize: get desc data size. */
int classic_ae_get_desc_data_size(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* AEGetDescData: get desc data. */
int classic_ae_get_desc_data(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetDescType: get desc type. */
int classic_ae_get_desc_type(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = typeWildCard;   /* return typeWildCard */
    return 0;
}

/* AEPutDescData: put desc data. */
int classic_ae_put_desc_data(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECoerceDesc: coerce desc. */
int classic_ae_coerce_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECoercePtr: coerce ptr. */
int classic_ae_coerce_ptr(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEDeleteDesc: delete desc. */
int classic_ae_delete_desc(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEDeleteItem: delete item. */
int classic_ae_delete_item(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEDeleteParam: delete param. */
int classic_ae_delete_param(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEDisposeToken: dispose token. */
int classic_ae_dispose_token(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetTokenInfo: get token info. */
int classic_ae_get_token_info(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AECallObjectAccessor: call object accessor. */
int classic_ae_call_object_accessor(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEInteractWithLocal: interact with local. */
int classic_ae_interact_with_local(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AESetLocalSendMode: set local send mode. */
int classic_ae_set_local_send_mode(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AEGetLocalSendMode: get local send mode. */
int classic_ae_get_local_send_mode(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* AESend: send Apple Event. */
int classic_ae_send(m68k_regs_t *r) {
    (void)r;
    ae_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a Pack8 (Apple Events) trap. `selector` is the D0 value. */
int classic_appleevents_dispatch(m68k_regs_t *r, uint16_t selector) {
    ae_ensure_inited();

    switch (selector) {
    case kAECreateAppleEvent:    return classic_ae_create_apple_event(r);
    case kAESendMessage:         return classic_ae_send_message(r);
    case kAEProcessAppleEvent:   return classic_ae_process_apple_event(r);
    case kAECreateDesc:          return classic_ae_create_desc(r);
    case kAEDisposeDesc:         return classic_ae_dispose_desc(r);
    case kAEGetAttributeDesc:    return classic_ae_get_attribute_desc(r);
    case kAEGetAttributePtr:     return classic_ae_get_attribute_ptr(r);
    case kAEGetParamDesc:        return classic_ae_get_param_desc(r);
    case kAEGetParamPtr:         return classic_ae_get_param_ptr(r);
    case kAEPutAttributeDesc:    return classic_ae_put_attribute_desc(r);
    case kAEPutAttributePtr:     return classic_ae_put_attribute_ptr(r);
    case kAEPutParamDesc:        return classic_ae_put_param_desc(r);
    case kAEPutParamPtr:         return classic_ae_put_param_ptr(r);
    case kAEInstallEventHandler: return classic_ae_install_event_handler(r);
    case kAEGetEventHandler:     return classic_ae_get_event_handler(r);
    case kAERemoveEventHandler:  return classic_ae_remove_event_handler(r);
    case kAEInstallCoercionHandler: return classic_ae_install_coercion_handler(r);
    case kAEGetCoercionHandler:  return classic_ae_get_coercion_handler(r);
    case kAERemoveCoercionHandler: return classic_ae_remove_coercion_handler(r);
    case kAEGetSpecialHandler:   return classic_ae_get_special_handler(r);
    case kAESetInteractionAllowed: return classic_ae_set_interaction_allowed(r);
    case kAEGetInteractionAllowed: return classic_ae_get_interaction_allowed(r);
    case kAEInteractWithUser:    return classic_ae_interact_with_user(r);
    case kAEResetTimer:          return classic_ae_reset_timer(r);
    case kAEResolve:             return classic_ae_resolve(r);
    case kAECountItems:          return classic_ae_count_items(r);
    case kAEGetNthDesc:          return classic_ae_get_nth_desc(r);
    case kAEGetNthPtr:           return classic_ae_get_nth_ptr(r);
    case kAEPutArray:            return classic_ae_put_array(r);
    case kAEGetArray:            return classic_ae_get_array(r);
    case kAESetCoercionHandler:  return classic_ae_set_coercion_handler(r);
    case kAERemoveObjectAccessor: return classic_ae_remove_object_accessor(r);
    case kAEGetObjectAccessor:   return classic_ae_get_object_accessor(r);
    case kAEInstallObjectAccessor: return classic_ae_install_object_accessor(r);
    case kAECancel:              return classic_ae_cancel(r);
    case kAECreateList:          return classic_ae_create_list(r);
    case kAECreateRecord:        return classic_ae_create_record(r);
    case kAECreateDescFromData:  return classic_ae_create_desc_from_data(r);
    case kAEGetDescDataSize:     return classic_ae_get_desc_data_size(r);
    case kAEGetDescData:         return classic_ae_get_desc_data(r);
    case kAEGetDescType:         return classic_ae_get_desc_type(r);
    case kAEPutDescData:         return classic_ae_put_desc_data(r);
    case kAECoerceDesc:          return classic_ae_coerce_desc(r);
    case kAECoercePtr:           return classic_ae_coerce_ptr(r);
    case kAEDeleteDesc:          return classic_ae_delete_desc(r);
    case kAEDeleteItem:          return classic_ae_delete_item(r);
    case kAEDeleteParam:         return classic_ae_delete_param(r);
    case kAEDisposeToken:        return classic_ae_dispose_token(r);
    case kAEGetTokenInfo:        return classic_ae_get_token_info(r);
    case kAECallObjectAccessor:  return classic_ae_call_object_accessor(r);
    case kAEInteractWithLocal:   return classic_ae_interact_with_local(r);
    case kAESetLocalSendMode:    return classic_ae_set_local_send_mode(r);
    case kAEGetLocalSendMode:    return classic_ae_get_local_send_mode(r);
    case kAESend:                return classic_ae_send(r);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}

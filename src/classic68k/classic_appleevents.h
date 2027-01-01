#ifndef CLASSIC68K_CLASSIC_APPLEEVENTS_H
#define CLASSIC68K_CLASSIC_APPLEEVENTS_H

#include <stdint.h>
#include "m68k.h"

/* classic_appleevents.h - Apple Events for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Apple Events via Pack8 dispatch (0xA816).  D0 = selector,
 * other args in registers/stack per Inside Macintosh.
 *
 * Bridges to macOS NSAppleEventDescriptor / NSAppleEventManager where
 * possible, with headless stubs for unsupported operations.
 */

#define CLASSIC_AE_MAX_EVENTS 16

/* Apple Event Manager error codes. */
#define kNoErr          0
#define kParamErr       -50
#define kMemFullErr     -108
#define kAEEventNotHandled  -1708
#define kAENotASpecialFunction    -1701
#define kAETimeout       -1702
#define kAENoUserInteractionAllowed -1703
#define kAEInvalidIndex   -1704
#define kAEInvalidKeyForm -1705
#define kAEUnknownSendMode -1706
#define kAEWaitReplyTimeout  -1707
#define kAENoSuchLogicalTerms -1709
#define kAECoercionFail   -1710
#define kAENeedValAccess   -1711
#define kAENotAnObjectSpec -1712
#define kAENoSuchObject   -1713
#define kAENotModifierKey -1714
#define kAEImpossibleSizeRange -1715
#define kAENotEmpty       -1716
#define kAENotAType       -1717
#define kAENotARecord     -1718
#define kAENoSuchType     -1719
#define kAEBadKeyForm     -1720

/* Pack8 (Apple Events) trap selectors. */
enum {
    kAECreateAppleEvent    = 0x00,
    kAESendMessage         = 0x01,
    kAEProcessAppleEvent   = 0x02,
    kAECreateDesc          = 0x03,
    kAEDisposeDesc         = 0x04,
    kAEGetAttributeDesc    = 0x05,
    kAEGetAttributePtr     = 0x06,
    kAEGetParamDesc        = 0x07,
    kAEGetParamPtr         = 0x08,
    kAEPutAttributeDesc    = 0x09,
    kAEPutAttributePtr     = 0x0A,
    kAEPutParamDesc        = 0x0B,
    kAEPutParamPtr         = 0x0C,
    kAEInstallEventHandler = 0x0D,
    kAEGetEventHandler     = 0x0E,
    kAERemoveEventHandler  = 0x0F,
    kAEInstallCoercionHandler = 0x10,
    kAEGetCoercionHandler  = 0x11,
    kAERemoveCoercionHandler = 0x12,
    kAEGetSpecialHandler   = 0x13,
    kAESetInteractionAllowed = 0x14,
    kAEGetInteractionAllowed = 0x15,
    kAEInteractWithUser    = 0x16,
    kAEResetTimer          = 0x17,
    kAEResolve             = 0x18,
    kAECountItems          = 0x19,
    kAEGetNthDesc          = 0x1A,
    kAEGetNthPtr           = 0x1B,
    kAEPutArray            = 0x1C,
    kAEGetArray            = 0x1D,
    kAESetCoercionHandler  = 0x1E,
    kAERemoveObjectAccessor = 0x1F,
    kAEGetObjectAccessor   = 0x20,
    kAEInstallObjectAccessor = 0x21,
    kAECancel              = 0x22,
    kAECreateList          = 0x23,
    kAECreateRecord        = 0x24,
    kAECreateDescFromData  = 0x25,
    kAEGetDescDataSize     = 0x26,
    kAEGetDescData         = 0x27,
    kAEGetDescType         = 0x28,
    kAEPutDescData         = 0x29,
    kAECoerceDesc          = 0x2A,
    kAECoercePtr           = 0x2B,
    kAEDeleteDesc          = 0x2C,
    kAEDeleteItem          = 0x2D,
    kAEDeleteParam         = 0x2E,
    kAEDisposeToken        = 0x2F,
    kAEGetTokenInfo        = 0x30,
    kAECallObjectAccessor  = 0x31,
    kAEInteractWithLocal   = 0x32,
    kAESetLocalSendMode    = 0x33,
    kAEGetLocalSendMode    = 0x34,
    kAESend                = 0x35,
};

/* Initialize Apple Events. */
void classic_appleevents_init(void);

/* Shut down Apple Events. */
void classic_appleevents_shutdown(void);

/* Dispatch a Pack8 (Apple Events) trap. `selector` is the D0 value.
   Returns 0 on success, -1 on error. */
int classic_appleevents_dispatch(m68k_regs_t *r, uint16_t selector);

#endif /* CLASSIC68K_CLASSIC_APPLEEVENTS_H */

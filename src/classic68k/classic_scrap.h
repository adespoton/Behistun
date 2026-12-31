#ifndef CLASSIC68K_CLASSIC_SCRAP_H
#define CLASSIC68K_CLASSIC_SCRAP_H

#include <stdint.h>

/* classic_scrap.h - Scrap Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Scrap Manager traps using NSPasteboard for host clipboard
 * integration.  Scrap data is stored in a static buffer and mirrored to
 * the host general pasteboard.
 *
 * ScrapInfo record layout (guest memory):
 *   scrapSize   (4) - size of scrap data in bytes
 *   scrapHandle (4) - handle to scrap data (synthetic pointer)
 *   scrapCount  (4) - zero (unused)
 *   scrapState  (4) - zero (unused)
 *   scrapName   (4) - zero (no desk scrap file)
 */

#define CLASSIC_SCRAP_MAX_SIZE (1024 * 1024)   /* 1 MB max scrap */

/* Initialize the Scrap Manager. */
void classic_scrap_init(void);

/* Shut down the Scrap Manager. */
void classic_scrap_shutdown(void);

/* ZeroScrap: clear the scrap.  Returns noErr. */
int classic_scrap_zero(void);

/* InfoScrap: fill in ScrapInfo at `info_ptr`.  Returns noErr. */
int classic_scrap_info(uint32_t info_ptr);

/* GetScrap: return a handle to scrap data in D0/A0.  Returns noErr. */
int classic_scrap_get(uint32_t *handle_out);

/* PutScrap: write `length` bytes from `src_ptr` to scrap.  Returns noErr. */
int classic_scrap_put(uint32_t src_ptr, uint32_t length);

#endif /* CLASSIC68K_CLASSIC_SCRAP_H */

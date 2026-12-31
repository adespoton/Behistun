#ifndef CLASSIC68K_CLASSIC_CARBON_H
#define CLASSIC68K_CLASSIC_CARBON_H

#include <stdint.h>
#include <stddef.h>

/* classic_carbon.h - Carbon front end for classic68k GUI execution.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Bridges classic Mac Toolbox traps to macOS Carbon APIs so that classic
 * 68k applications can display real windows, menus, and receive real events
 * (including Command-Q to quit).
 *
 * This module is initialized once before the 68k run loop starts.  All
 * public functions are called from trap dispatch handlers in trap_dispatch.c.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the Carbon front end.  Creates the menu bar window and
   installs the event loop timer.  Returns 0 on success. */
int classic_carbon_init(void);

/* Shut down the Carbon front end. */
void classic_carbon_shutdown(void);

/* Pump the Carbon event loop once (non-blocking).  Called between
   68k instruction slices so that host events (mouse, keyboard, window
   updates) are processed.  Returns 0 on success, -1 if quit requested. */
int classic_carbon_poll(void);

/* Headless-survey mode: when non-zero, all classic_carbon_* host UI calls
   are skipped (no-op), allowing exhaustive testing of non-UI traps and
   logic paths without connecting to the host UI.  Set by the
   CLASSIC68K_HEADLESS environment variable. */
extern int g_classic68k_headless;

/* Create a Carbon window for a classic window.  Maps the guest window
   pointer to a Carbon WindowRef.  Returns 0 on success. */
int classic_carbon_window_create(uint32_t guest_window_ptr,
                                 const char *title,
                                 int16_t top, int16_t left,
                                 int16_t bottom, int16_t right,
                                 int visible);

/* Show/hide a Carbon window for a guest window pointer. */
int classic_carbon_window_show(uint32_t guest_window_ptr);
int classic_carbon_window_hide(uint32_t guest_window_ptr);

/* Set the title of a Carbon window for a guest window pointer. */
int classic_carbon_window_set_title(uint32_t guest_window_ptr,
                                    const char *title);

/* Close and dispose a Carbon window for a guest window pointer. */
int classic_carbon_window_close(uint32_t guest_window_ptr);

/* Get the front-most guest window pointer (from Carbon). */
uint32_t classic_carbon_front_window(void);

/* Draw the menu bar (redraw all Carbon menus). */
int classic_carbon_draw_menubar(void);

/* Render all pending QuickDraw draw ops into the front Carbon window
   using Core Graphics (GPU-accelerated via the window's backing store).
   Called between instruction slices so Classic Mac drawing appears on
   the host display.  Returns 0 on success. */
int classic_carbon_draw_flush(void);

/* Create a Carbon menu.  Returns 0 on success. */
int classic_carbon_menu_create(int16_t menu_id, const char *title);

/* Dispose a Carbon menu. */
int classic_carbon_menu_dispose(int16_t menu_id);

/* Append an item to a Carbon menu by menu ID.  Returns 0 on success. */
int classic_carbon_menu_append(int16_t menu_id, const char *title);

/* Enable/disable a menu item. */
int classic_carbon_menu_enable(int16_t menu_id, int16_t item, int enable);

/* Check/uncheck a menu item. */
int classic_carbon_menu_check(int16_t menu_id, int16_t item, int check);

/* Get menu handle by menu ID. */
int classic_carbon_menu_get_handle(int16_t menu_id, uint32_t *handle_out);

/* Calculate menu size. */
int classic_carbon_menu_calc_size(int16_t menu_id);

/* Set the menu bar from a list of menu resource IDs. */
int classic_carbon_set_menubar(uint32_t menu_bar_ptr);

/* Check if Command-Q was requested (app should quit). */
int classic_carbon_quit_requested(void);

/* Reset the quit flag. */
void classic_carbon_quit_reset(void);

/* Handle a key event from Carbon: return 1 if Command-Q, 0 otherwise. */
int classic_carbon_key_down(uint32_t modifiers, uint32_t key_code);

/* ---- Alert Manager ---- */

/* Show a note/caution/stop alert.  `kind` = 0 (note), 1 (caution), 2 (stop).
   Returns the item hit in *item_out (1 = OK).  Returns 0 on success. */
int classic_carbon_alert(int kind, uint32_t *item_out);

/* Set the four ParamText substitution strings.  s0-s3 are Pascal string
   pointers (or 0 for empty).  Returns 0 on success. */
int classic_carbon_param_text(uint32_t s0, uint32_t s1,
                              uint32_t s2, uint32_t s3);

/* Play the system error sound.  Returns 0 on success. */
int classic_carbon_error_sound(void);

/* ---- Standard File Package ---- */

/* Show a standard open file panel via NSOpenPanel.  Returns item hit
   (1 = Open, 2 = Cancel) in *item_out.  The selected file path (Pascal
   string) is written to `reply_ptr` if non-zero. */
int classic_carbon_sf_get_file(uint32_t reply_ptr, uint32_t *item_out);

/* Show a standard save file panel via NSSavePanel.  Returns item hit
   (1 = Save, 2 = Cancel) in *item_out.  The selected file path (Pascal
   string) is written to `reply_ptr` if non-zero. */
int classic_carbon_sf_put_file(uint32_t reply_ptr, uint32_t *item_out);

/* ---- Dialog Manager (Carbon front end) ---- */

/* Create a Carbon window for a classic dialog.  Maps the guest dialog
   pointer to a Carbon WindowRef.  Returns 0 on success. */
int classic_carbon_dialog_create(uint32_t guest_dialog_ptr,
                                 const char *title,
                                 int16_t top, int16_t left,
                                 int16_t bottom, int16_t right,
                                 int visible);

/* Show/hide a Carbon dialog window for a guest dialog pointer. */
int classic_carbon_dialog_show(uint32_t guest_dialog_ptr);
int classic_carbon_dialog_hide(uint32_t guest_dialog_ptr);

/* Close and dispose a Carbon dialog window for a guest dialog pointer. */
int classic_carbon_dialog_close(uint32_t guest_dialog_ptr);

/* Run a modal dialog event loop.  A0 = dialog pointer, D0 = item hit.
   Returns 0 on success. */
int classic_carbon_modal_dialog(uint32_t guest_dialog_ptr, uint16_t *item_out);

/* Handle dialog mouse/key events.  D0 = event mask, A0 = event record,
   D1 = item hit (output).  Returns 0 on success. */
int classic_carbon_dialog_select(uint32_t guest_event_ptr,
                                 uint32_t *d0_out,
                                 uint32_t *a0_out,
                                 uint16_t *item_out);

/* Find dialog item for an event.  A0 = dialog pointer, D0 = event.
   D1 = item number (output), A1 = item handle (output).
   Returns 0 on success. */
int classic_carbon_find_dialog_item(uint32_t guest_dialog_ptr,
                                    uint16_t event,
                                    uint16_t *item_out,
                                    uint32_t *item_handle_out);

/* ---- Control Manager (Carbon front end) ---- */

/* Create a Carbon control for a classic control.  Maps the guest control
   handle to an AppKit NSControl.  Returns 0 on success. */
int classic_carbon_control_create(uint32_t guest_control_ptr,
                                  const char *title,
                                  int16_t top, int16_t left,
                                  int16_t bottom, int16_t right,
                                  int control_type);

/* Dispose a Carbon control for a guest control handle. */
int classic_carbon_control_dispose(uint32_t guest_control_ptr);

/* Show/hide a Carbon control for a guest control handle. */
int classic_carbon_control_show(uint32_t guest_control_ptr);
int classic_carbon_control_hide(uint32_t guest_control_ptr);

/* Highlight/unhighlight a Carbon control (hilite=0 means enabled). */
int classic_carbon_control_hilite(uint32_t guest_control_ptr, int16_t hilite);

/* Set/get control value. */
int classic_carbon_control_set_value(uint32_t guest_control_ptr, int16_t value);
int classic_carbon_control_get_value(uint32_t guest_control_ptr, int16_t *value_out);

/* Set/get control minimum/maximum. */
int classic_carbon_control_set_min(uint32_t guest_control_ptr, int16_t min_val);
int classic_carbon_control_get_min(uint32_t guest_control_ptr, int16_t *min_out);
int classic_carbon_control_set_max(uint32_t guest_control_ptr, int16_t max_val);
int classic_carbon_control_get_max(uint32_t guest_control_ptr, int16_t *max_out);

/* Track mouse in control.  Returns part code in *part_out. */
int classic_carbon_control_track(uint32_t guest_control_ptr, uint16_t *part_out);

/* Dispose all controls. */
int classic_carbon_control_kill_all(void);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_CARBON_H */

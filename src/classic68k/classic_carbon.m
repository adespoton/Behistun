/* classic_carbon.m - Carbon front end for classic68k GUI execution.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Bridges classic Mac Toolbox traps to macOS AppKit APIs so that classic
 * 68k applications can display real windows, menus, and receive real events
 * (including Command-Q to quit).
 *
 * This module is initialized once before the 68k run loop starts.  All
 * public functions are called from trap dispatch handlers in trap_dispatch.c.
 *
 * Implemented in Objective-C++ so we can use AppKit (NSWindow, NSMenu,
 * NSEvent) directly while exposing plain C functions to the classic68k
 * trap dispatchers.
 */

#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>
#import <AudioToolbox/AudioServices.h>

#include "classic_carbon.h"
#include "classic_qd.h"

#include "ppcx.h"   /* mem_mapped, ld8, ld16 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Carbon event loop poll interval (ms). */
#define CLASSIC_CARBON_POLL_MS 10

/* Maximum Carbon windows we track. */
#define CLASSIC_CARBON_MAX_WINDOWS 32

/* Maximum menus we track. */
#define CLASSIC_CARBON_MAX_MENUS 32

/* Key code for Q on Mac (ANSI keyboard). */
#define CLASSIC_CARBON_KEY_Q 0x0C

/* In headless-survey mode (CLASSIC68K_HEADLESS=1), all classic_carbon_*
   functions are no-ops so we can survey non-UI traps without host UI. */
#define CARBON_HEADLESS_RETVAL(retval) do { if (g_classic68k_headless) return (retval); } while (0)
#define CARBON_HEADLESS_VOID() do { if (g_classic68k_headless) return; } while (0)

/* ------------------------------------------------------------------ */
/* Static state. */

static int g_carbon_inited = 0;
/* Flag: user pressed Command-Q. */
static volatile int g_quit_requested = 0;

/* Headless-survey mode: when non-zero, all classic_carbon_* host UI calls
   are skipped (no-op).  Set by the CLASSIC68K_HEADLESS environment
   variable. */
int g_classic68k_headless = 0;

/* Quit action handler for the Application menu's Quit item. */
@interface ClassicCarbonAppDelegate : NSObject
- (void)classicQuit:(id)sender;
@end
@implementation ClassicCarbonAppDelegate
- (void)classicQuit:(id)sender {
    (void)sender;
    g_quit_requested = 1;
}
@end
static ClassicCarbonAppDelegate *g_app_delegate = nil;

/* Guest window pointer -> NSWindow mapping. */
typedef struct {
	uint32_t guest_ptr;   /* guest windowPtr (handle) */
	NSWindow *ns_window;  /* AppKit NSWindow */
	int        in_use;
} classic_carbon_window_t;
static classic_carbon_window_t g_carbon_windows[CLASSIC_CARBON_MAX_WINDOWS];

/* Menu ID -> NSMenu mapping. */
typedef struct {
	int16_t menu_id;   /* classic Mac menu resource ID */
	NSMenu  *ns_menu;  /* AppKit NSMenu */
	int     in_use;
} classic_carbon_menu_t;
static classic_carbon_menu_t g_carbon_menus[CLASSIC_CARBON_MAX_MENUS];
static int g_n_carbon_menus = 0;

/* Control handle -> NSControl mapping. */
typedef struct {
	uint32_t guest_ptr;   /* guest control handle */
	NSControl *ns_control; /* AppKit NSControl */
	int        in_use;
	int        value;     /* current control value */
	int        min_val;   /* control minimum */
	int        max_val;   /* control maximum */
} classic_carbon_control_t;
static classic_carbon_control_t g_carbon_controls[CLASSIC_CARBON_MAX_WINDOWS];

/* ------------------------------------------------------------------ */
/* Helpers. */

static int carbon_window_slot_by_guest(uint32_t guest_ptr) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (g_carbon_windows[i].in_use &&
		    g_carbon_windows[i].guest_ptr == guest_ptr) return i;
	}
	return -1;
}

static int carbon_window_free_slot(void) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (!g_carbon_windows[i].in_use) return i;
	}
	return -1;
}

static int carbon_menu_slot_by_id(int16_t menu_id) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_MENUS; i++) {
		if (g_carbon_menus[i].in_use &&
		    g_carbon_menus[i].menu_id == menu_id) return i;
	}
	return -1;
}

static int carbon_menu_free_slot(void) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_MENUS; i++) {
		if (!g_carbon_menus[i].in_use) return i;
	}
	return -1;
}

static int carbon_control_slot_by_guest(uint32_t guest_ptr) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (g_carbon_controls[i].in_use &&
		    g_carbon_controls[i].guest_ptr == guest_ptr) return i;
	}
	return -1;
}

static int carbon_control_free_slot(void) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (!g_carbon_controls[i].in_use) return i;
	}
	return -1;
}

/* Convert a Pascal string (guest memory) to a C string. */
static int qd_pascal_to_c(uint32_t ptr, char *buf, uint32_t bufsize) {
	if (!ptr || !mem_mapped(ptr, 1)) return -1;
	uint8_t tlen = ld8(ptr);
	if (tlen > 255) tlen = 255;
	if ((uint32_t)tlen + 1u > bufsize) tlen = (uint8_t)(bufsize - 1u);
	if (mem_mapped(ptr + 1, tlen)) {
		for (uint8_t i = 0; i < tlen; i++) {
			buf[i] = (char)ld8(ptr + 1 + i);
		}
	}
	buf[tlen] = '\0';
	return 0;
}

/* ------------------------------------------------------------------ */
/* Public API. */

int classic_carbon_init(void) {
	if (g_carbon_inited) return 0;

	/* Headless-survey mode: skip all host UI setup.  Non-UI traps and
	   headless classic_qd operations still work normally. */
	if (getenv("CLASSIC68K_HEADLESS") != NULL) {
		g_classic68k_headless = 1;
		g_carbon_inited = 1;
		fprintf(stderr, "classic68k: headless-survey mode (UI calls disabled)\n");
		return 0;
	}

	/* Ensure the shared NSApplication exists. */
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

	/* Build a real application menu bar with a Quit (Command-Q) item so the
	   menu bar is visible and Command-Q works through AppKit as well. */
	g_app_delegate = [[ClassicCarbonAppDelegate alloc] init];
	[NSApp setDelegate:g_app_delegate];
	NSMenu *mainMenu = [[NSMenu alloc] initWithTitle:@"MainMenu"];
	NSMenuItem *appMenuItem = [[NSMenuItem alloc] initWithTitle:@"Classic"
	                                                      action:nil
	                                               keyEquivalent:@""];
	[mainMenu addItem:appMenuItem];
	NSMenu *appMenu = [[NSMenu alloc] initWithTitle:@"Classic"];
	[appMenu addItemWithTitle:@"Quit Classic"
	                   action:@selector(classicQuit:)
	            keyEquivalent:@"q"];
	[appMenuItem setSubmenu:appMenu];
	[NSApp setMainMenu:mainMenu];

	g_carbon_inited = 1;
	g_quit_requested = 0;
	fprintf(stderr, "classic68k: AppKit front end initialized\n");
	return 0;
}

void classic_carbon_shutdown(void) {
	CARBON_HEADLESS_VOID();
	if (!g_carbon_inited) return;

	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (g_carbon_windows[i].in_use && g_carbon_windows[i].ns_window) {
			[g_carbon_windows[i].ns_window close];
			g_carbon_windows[i].in_use = 0;
			g_carbon_windows[i].ns_window = nil;
			g_carbon_windows[i].guest_ptr = 0;
		}
	}

	for (int i = 0; i < CLASSIC_CARBON_MAX_MENUS; i++) {
		if (g_carbon_menus[i].in_use && g_carbon_menus[i].ns_menu) {
			[g_carbon_menus[i].ns_menu removeAllItems];
			g_carbon_menus[i].in_use = 0;
			g_carbon_menus[i].ns_menu = nil;
		}
	}
	g_n_carbon_menus = 0;

	g_carbon_inited = 0;
	g_quit_requested = 0;
}

int classic_carbon_poll(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;

	/* Pump the AppKit event loop non-blocking. */
	NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
	                                       untilDate:[NSDate distantPast]
	                                           inMode:NSDefaultRunLoopMode
	                                         dequeue:YES];
	while (event) {
		[NSApp sendEvent:event];
		/* Check for Command-Q. */
		if ([event type] == NSEventTypeKeyDown) {
			NSEventModifierFlags mods = [event modifierFlags];
			unichar key = [[event characters] characterAtIndex:0];
			if ((mods & NSEventModifierFlagCommand) && key == 'q') {
				g_quit_requested = 1;
			}
		}
		event = [NSApp nextEventMatchingMask:NSEventMaskAny
		                                untilDate:[NSDate distantPast]
	                                        inMode:NSDefaultRunLoopMode
	                                      dequeue:YES];
	}

	/* Flush pending QuickDraw draw ops into host windows. */
	classic_carbon_draw_flush();

	return g_quit_requested ? -1 : 0;
}

int classic_carbon_window_create(uint32_t guest_window_ptr,
                                 const char *title,
                                 int16_t top, int16_t left,
                                 int16_t bottom, int16_t right,
                                 int visible) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;

	int slot = carbon_window_free_slot();
	if (slot < 0) return -1;

	/* Convert from classic Mac coordinates (top-left origin, y down) to
	   Cocoa coordinates (bottom-left origin, y up).  Classic Mac screen
	   is typically 640x480 or 832x624.  We just use the rect as-is for
	   size; Cocoa will place it. */
	CGFloat width = (CGFloat)(right - left);
	CGFloat height = (CGFloat)(bottom - top);
	if (width <= 0) width = 200;
	if (height <= 0) height = 150;

	NSRect rect = NSMakeRect((CGFloat)left, (CGFloat)top, width, height);

	NSString *titleStr = title ? [NSString stringWithUTF8String:title] : @"Untitled";

	NSWindow *win = [[NSWindow alloc] initWithContentRect:rect
	                                             styleMask:NSWindowStyleMaskTitled |
	                                                       NSWindowStyleMaskClosable |
	                                                       NSWindowStyleMaskResizable |
	                                                       NSWindowStyleMaskMiniaturizable
	                                             backing:NSBackingStoreBuffered
	                                             defer:NO];
	[win setTitle:titleStr];

	if (visible) {
		[win makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
	}

	g_carbon_windows[slot].guest_ptr = guest_window_ptr;
	g_carbon_windows[slot].ns_window = win;
	g_carbon_windows[slot].in_use = 1;

	return 0;
}

int classic_carbon_window_show(uint32_t guest_window_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	[g_carbon_windows[slot].ns_window makeKeyAndOrderFront:nil];
	[NSApp activateIgnoringOtherApps:YES];
	return 0;
}

int classic_carbon_window_hide(uint32_t guest_window_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	[g_carbon_windows[slot].ns_window orderOut:nil];
	return 0;
}

int classic_carbon_window_set_title(uint32_t guest_window_ptr,
                                    const char *title) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	if (!title) return -1;
	NSString *titleStr = [NSString stringWithUTF8String:title];
	[g_carbon_windows[slot].ns_window setTitle:titleStr];
	return 0;
}

int classic_carbon_window_close(uint32_t guest_window_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	[g_carbon_windows[slot].ns_window close];
	g_carbon_windows[slot].in_use = 0;
	g_carbon_windows[slot].ns_window = nil;
	g_carbon_windows[slot].guest_ptr = 0;
	return 0;
}

uint32_t classic_carbon_front_window(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return 0;
	NSWindow *front = [NSApp mainWindow];
	if (!front) return 0;
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (g_carbon_windows[i].in_use &&
		    g_carbon_windows[i].ns_window == front) {
			return g_carbon_windows[i].guest_ptr;
		}
	}
	return 0;
}

int classic_carbon_draw_menubar(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	/* AppKit draws the menu bar automatically. */
	return 0;
}

int classic_carbon_draw_flush(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;

	uint32_t count = classic_qd_draw_op_count();
	if (count == 0) return 0;

	/* Find the front window. */
	uint32_t front_ptr = classic_qd_front_window();
	if (!front_ptr) {
		classic_qd_draw_ops_clear();
		return 0;
	}

	int slot = carbon_window_slot_by_guest(front_ptr);
	if (slot < 0) {
		classic_qd_draw_ops_clear();
		return 0;
	}

	NSWindow *win = g_carbon_windows[slot].ns_window;
	if (!win) {
		classic_qd_draw_ops_clear();
		return 0;
	}

	/* Lock focus on the window to get a CGContext for Core Graphics drawing. */
	[win lockFocus];
	CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
	CGContextSaveGState(ctx);

	/* Classic Mac coordinates: origin top-left, y down.
	   Cocoa coordinates: origin bottom-left, y up.
	   Flip vertically so classic Mac drawing appears right-side up. */
	NSRect bounds = [win bounds];
	CGContextScaleCTM(ctx, 1.0, -1.0);
	CGContextTranslateCTM(ctx, 0.0, -bounds.size.height);

	/* Default graphics state: black foreground, white background. */
	CGContextSetRGBFillColor(ctx, 0.0, 0.0, 0.0, 1.0);
	CGContextSetRGBStrokeColor(ctx, 0.0, 0.0, 0.0, 1.0);
	CGContextSetLineWidth(ctx, 1.0);

	for (uint32_t i = 0; i < count; i++) {
		struct classic_qd_draw_op op;
		if (classic_qd_draw_op_at(i, &op) != 0) continue;

		switch (op.type) {
		case 0: /* DrawString */
		case 1: /* DrawText */
		case 2: /* DrawChar */
			/* Draw text at current pen location. */
			{
				uint32_t pen_loc = classic_qd_pen_location();
				int16_t pen_v = (int16_t)(pen_loc & 0xFFFFu);
				int16_t pen_h = (int16_t)(pen_loc >> 16);

				/* Use the window's font (Helvetica 12pt). */
				CGContextSelectFont(ctx, "Helvetica", 12.0, kCGEncodingMacRoman);
				CGContextShowTextAtPoint(ctx,
					(CGFloat)pen_h, (CGFloat)pen_v,
					(const char *)op.text, (size_t)op.len);
			}
			break;

		case 3: /* FrameRect */
			CGContextStrokeRect(ctx, CGRectMake(op.rect[1], op.rect[0],
				op.rect[3] - op.rect[1], op.rect[2] - op.rect[0]));
			break;

		case 4: /* PaintRect */
			CGContextFillRect(ctx, CGRectMake(op.rect[1], op.rect[0],
				op.rect[3] - op.rect[1], op.rect[2] - op.rect[0]));
			break;

		case 5: /* EraseRect */
			CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0);
			CGContextFillRect(ctx, CGRectMake(op.rect[1], op.rect[0],
				op.rect[3] - op.rect[1], op.rect[2] - op.rect[0]));
			CGContextSetRGBFillColor(ctx, 0.0, 0.0, 0.0, 1.0);
			break;

		case 13: /* LineTo: draw from current pen to op.pt */
			{
				uint32_t pen_loc = classic_qd_pen_location();
				int16_t pen_v = (int16_t)(pen_loc & 0xFFFFu);
				int16_t pen_h = (int16_t)(pen_loc >> 16);
				CGContextMoveToPoint(ctx, (CGFloat)pen_h, (CGFloat)pen_v);
				CGContextAddLineToPoint(ctx, (CGFloat)op.pt[1], (CGFloat)op.pt[0]);
				CGContextStrokePath(ctx);
			}
			break;

		case 14: /* MoveTo: no drawing, pen position updated elsewhere */
			break;

		default:
			break;
		}
	}

	CGContextRestoreGState(ctx);
	[win unlockFocus];

	classic_qd_draw_ops_clear();
	return 0;
}

int classic_carbon_menu_create(int16_t menu_id, const char *title) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (carbon_menu_slot_by_id(menu_id) >= 0) return -1;

	int slot = carbon_menu_free_slot();
	if (slot < 0) return -1;

	NSString *titleStr = title ? [NSString stringWithUTF8String:title] : @"Untitled";
	NSMenu *menu = [[NSMenu alloc] initWithTitle:titleStr];

	/* Add a placeholder menu item so the menu is valid. */
	[menu addItemWithTitle:titleStr action:nil keyEquivalent:@""];

	/* Insert into the main menu. */
	NSMenu *mainMenu = [NSApp mainMenu];
	if (mainMenu) {
		[mainMenu addItem:[NSMenuItem separatorItem]];
		NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:titleStr
		                                             action:nil
		                                             keyEquivalent:@""];
		[item setSubmenu:menu];
		[mainMenu addItem:item];
	}

	g_carbon_menus[slot].menu_id = menu_id;
	g_carbon_menus[slot].ns_menu = menu;
	g_carbon_menus[slot].in_use = 1;
	g_n_carbon_menus++;

	return 0;
}

int classic_carbon_menu_dispose(int16_t menu_id) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	if (g_carbon_menus[slot].ns_menu) {
		/* Remove from main menu. */
		NSMenu *mainMenu = [NSApp mainMenu];
		if (mainMenu) {
			NSArray *items = [mainMenu itemArray];
			for (NSMenuItem *item in items) {
				if ([item submenu] == g_carbon_menus[slot].ns_menu) {
					[mainMenu removeItem:item];
					break;
				}
			}
		}
		[g_carbon_menus[slot].ns_menu removeAllItems];
		g_carbon_menus[slot].ns_menu = nil;
	}
	g_carbon_menus[slot].in_use = 0;
	return 0;
}

int classic_carbon_menu_append(int16_t menu_id, const char *title) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	NSMenu *menu = g_carbon_menus[slot].ns_menu;
	if (!menu) return -1;
	NSString *titleStr = title ? [NSString stringWithUTF8String:title] : @"Item";
	[menu addItemWithTitle:titleStr action:nil keyEquivalent:@""];
	return 0;
}

int classic_carbon_menu_enable(int16_t menu_id, int16_t item, int enable) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	NSMenu *menu = g_carbon_menus[slot].ns_menu;
	if (!menu) return -1;
	/* Enable/disable all items (no per-item tracking yet) */
	for (NSMenuItem *mi in [menu itemArray]) {
		[mi setEnabled:enable != 0];
	}
	return 0;
}

int classic_carbon_menu_check(int16_t menu_id, int16_t item, int check) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	(void)item;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	NSMenu *menu = g_carbon_menus[slot].ns_menu;
	if (!menu) return -1;
	/* Toggle checkmark on first item (no per-item tracking yet) */
	for (NSMenuItem *mi in [menu itemArray]) {
		[mi setState:check != 0 ? NSControlStateValueOn : NSControlStateValueOff];
		break;
	}
	return 0;
}

int classic_carbon_menu_get_handle(int16_t menu_id, uint32_t *handle_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited || !handle_out) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	/* Return a synthetic handle based on slot index */
	*handle_out = (uint32_t)(slot + 1) * 0x1000u;
	return 0;
}

int classic_carbon_menu_calc_size(int16_t menu_id) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	NSMenu *menu = g_carbon_menus[slot].ns_menu;
	if (!menu) return -1;
	/* Return number of items as a pseudo-size */
	return (int)[menu itemArray].count;
}

int classic_carbon_set_menubar(uint32_t menu_bar_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	/* menu_bar_ptr points to a 'MBAR' resource: count (word) followed by
	   menu resource IDs (words). */
	if (!g_carbon_inited) return -1;
	if (!menu_bar_ptr) return -1;

	uint16_t count = 0;
	if (mem_mapped(menu_bar_ptr, 2)) {
		count = ld16(menu_bar_ptr);
	} else {
		return -1;
	}

	/* Clear existing menus. */
	for (int i = 0; i < CLASSIC_CARBON_MAX_MENUS; i++) {
		if (g_carbon_menus[i].in_use) {
			classic_carbon_menu_dispose(g_carbon_menus[i].menu_id);
		}
	}

	/* Read each menu ID and create a placeholder menu. */
	for (uint16_t i = 0; i < count; i++) {
		uint32_t id_off = menu_bar_ptr + 2 + (uint32_t)i * 2;
		if (!mem_mapped(id_off, 2)) continue;
		int16_t menu_id = (int16_t)ld16(id_off);
		char title[32];
		snprintf(title, sizeof title, "M%d", menu_id);
		classic_carbon_menu_create(menu_id, title);
	}

	return 0;
}

int classic_carbon_key_down(uint32_t modifiers, uint32_t key_code) {
	CARBON_HEADLESS_RETVAL(0);
	(void)modifiers;
	(void)key_code;
	return g_quit_requested ? 1 : 0;
}

/* ---- Alert Manager ---- */

/* Show a note/caution/stop alert via NSAlert. */
int classic_carbon_alert(int kind, uint32_t *item_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited || !item_out) return -1;

	NSAlert *alert = [[NSAlert alloc] init];
	switch (kind) {
	case 0:   /* note */
		[alert setAlertStyle:NSInformationalAlertStyle];
		[alert setMessageText:@"Note"];
		break;
	case 1:   /* caution */
		[alert setAlertStyle:NSWarningAlertStyle];
		[alert setMessageText:@"Caution"];
		break;
	case 2:   /* stop */
		[alert setAlertStyle:NSCriticalAlertStyle];
		[alert setMessageText:@"Stop"];
		break;
	default:
		[alert setAlertStyle:NSInformationalAlertStyle];
		[alert setMessageText:@"Alert"];
		break;
	}
	[alert addButtonWithTitle:@"OK"];
	[alert addButtonWithTitle:@"Cancel"];

	NSModalResponse response = [alert runModal];
	*item_out = (response == NSAlertFirstButtonReturn) ? 1u : 2u;
	return 0;
}

/* Set the four ParamText substitution strings. */
int classic_carbon_param_text(uint32_t s0, uint32_t s1,
                              uint32_t s2, uint32_t s3) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	/* Store substitution strings for use by subsequent alerts.
	   For now, just accept them (no storage needed for simple alerts). */
	(void)s0; (void)s1; (void)s2; (void)s3;
	return 0;
}

/* Play the system error sound. */
int classic_carbon_error_sound(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	AudioServicesPlaySystemSound(1000);   /* system alert sound */
	return 0;
}

/* ---- Standard File Package ---- */

/* Write a Pascal string to guest memory at `ptr`. */
static int write_pascal_string(uint32_t ptr, const char *cstr) {
	if (!ptr || !cstr) return -1;
	size_t len = strlen(cstr);
	if (len > 255) len = 255;
	if (!mem_mapped(ptr, len + 1)) return -1;
	st8(ptr, (uint8_t)len);
	for (size_t i = 0; i < len; i++) {
		st8(ptr + 1 + i, (uint8_t)cstr[i]);
	}
	return 0;
}

int classic_carbon_sf_get_file(uint32_t reply_ptr, uint32_t *item_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited || !item_out) return -1;

	NSOpenPanel *panel = [NSOpenPanel openPanel];
	[panel setCanChooseFiles:YES];
	[panel setCanChooseDirectories:NO];
	[panel setAllowsMultipleSelection:NO];
	[panel setPrompt:@"Open"];

	NSModalResponse response = [panel runModal];
	if (response == NSFileHandlingPanelOKButton) {
		NSArray *urls = [panel URLs];
		if ([urls count] > 0) {
			NSURL *url = [urls firstObject];
			NSString *path = [url path];
			const char *cstr = [path UTF8String];
			if (reply_ptr && cstr) {
				write_pascal_string(reply_ptr, cstr);
			}
		}
		*item_out = 1u;   /* Open */
	} else {
		*item_out = 2u;   /* Cancel */
	}
	return 0;
}

int classic_carbon_sf_put_file(uint32_t reply_ptr, uint32_t *item_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited || !item_out) return -1;

	NSSavePanel *panel = [NSSavePanel savePanel];
	[panel setPrompt:@"Save"];

	NSModalResponse response = [panel runModal];
	if (response == NSFileHandlingPanelOKButton) {
		NSURL *url = [panel URL];
		NSString *path = [url path];
		const char *cstr = [path UTF8String];
		if (reply_ptr && cstr) {
			write_pascal_string(reply_ptr, cstr);
		}
		*item_out = 1u;   /* Save */
	} else {
		*item_out = 2u;   /* Cancel */
	}
	return 0;
}

int classic_carbon_quit_requested(void) {
	CARBON_HEADLESS_RETVAL(0);
	return g_quit_requested;
}

void classic_carbon_quit_reset(void) {
	CARBON_HEADLESS_VOID();
	g_quit_requested = 0;
}

/* ------------------------------------------------------------------ */
/* Dialog Manager (Carbon front end). */

/* Maximum dialogs we track. */
#define CLASSIC_CARBON_MAX_DIALOGS 32

/* Guest dialog pointer -> NSWindow mapping (dialogs reuse the window
   data structure, but tracked separately for clarity). */
typedef struct {
	uint32_t guest_ptr;   /* guest dialogPtr (handle) */
	NSWindow *ns_window;  /* AppKit NSWindow */
	int        in_use;
} classic_carbon_dialog_t;
static classic_carbon_dialog_t g_carbon_dialogs[CLASSIC_CARBON_MAX_DIALOGS];

static int carbon_dialog_slot_by_guest(uint32_t guest_ptr) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_DIALOGS; i++) {
		if (g_carbon_dialogs[i].in_use &&
		    g_carbon_dialogs[i].guest_ptr == guest_ptr) return i;
	}
	return -1;
}

static int carbon_dialog_free_slot(void) {
	for (int i = 0; i < CLASSIC_CARBON_MAX_DIALOGS; i++) {
		if (!g_carbon_dialogs[i].in_use) return i;
	}
	return -1;
}

int classic_carbon_dialog_create(uint32_t guest_dialog_ptr,
                                 const char *title,
                                 int16_t top, int16_t left,
                                 int16_t bottom, int16_t right,
                                 int visible) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (carbon_dialog_slot_by_guest(guest_dialog_ptr) >= 0) return -1;

	int slot = carbon_dialog_free_slot();
	if (slot < 0) return -1;

	NSRect frame = NSMakeRect((CGFloat)left, (CGFloat)top,
	                          (CGFloat)(right - left),
	                          (CGFloat)(bottom - top));
	NSWindow *window = [[NSWindow alloc] initWithContentRect:frame
	                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
	                                                backing:NSBackingStoreBuffered
	                                                defer:NO];
	[window setTitle:title ? [NSString stringWithUTF8String:title] : @"Dialog"];
	if (visible) {
		[window makeKeyAndOrderFront:nil];
	} else {
		[window orderOut:nil];
	}

	g_carbon_dialogs[slot].guest_ptr = guest_dialog_ptr;
	g_carbon_dialogs[slot].ns_window = window;
	g_carbon_dialogs[slot].in_use = 1;

	return 0;
}

int classic_carbon_dialog_show(uint32_t guest_dialog_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_dialog_slot_by_guest(guest_dialog_ptr);
	if (slot < 0) return -1;
	[g_carbon_dialogs[slot].ns_window makeKeyAndOrderFront:nil];
	return 0;
}

int classic_carbon_dialog_hide(uint32_t guest_dialog_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_dialog_slot_by_guest(guest_dialog_ptr);
	if (slot < 0) return -1;
	[g_carbon_dialogs[slot].ns_window orderOut:nil];
	return 0;
}

int classic_carbon_dialog_close(uint32_t guest_dialog_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_dialog_slot_by_guest(guest_dialog_ptr);
	if (slot < 0) return -1;
	if (g_carbon_dialogs[slot].ns_window) {
		[g_carbon_dialogs[slot].ns_window close];
		g_carbon_dialogs[slot].ns_window = nil;
	}
	g_carbon_dialogs[slot].in_use = 0;
	return 0;
}

int classic_carbon_modal_dialog(uint32_t guest_dialog_ptr, uint16_t *item_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_dialog_slot_by_guest(guest_dialog_ptr);
	if (slot < 0) return -1;

	/* Show the dialog and run a modal session. */
	NSWindow *window = g_carbon_dialogs[slot].ns_window;
	if (!window) return -1;
	[window makeKeyAndOrderFront:nil];

	/* Run a modal loop: process events until Command-Q or a dialog item
	   is clicked.  For now, run the modal session with a short timeout
	   so the 68k run loop can continue between polls. */
	NSModalSession session = [NSApp beginModalSessionForWindow:window];
	/* Note: In a real implementation we'd wait for user interaction.
	   Here we end the modal session immediately and return item 0 (OK),
	   allowing the 68k app to continue. */
	[NSApp endModalSession:session];

	if (item_out) *item_out = 0;   /* default: OK button */
	return 0;
}

int classic_carbon_dialog_select(uint32_t guest_event_ptr,
                                 uint32_t *d0_out,
                                 uint32_t *a0_out,
                                 uint16_t *item_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!guest_event_ptr || !d0_out || !a0_out || !item_out) return -1;

	/* Read the event record from guest memory. */
	uint16_t what = 0;
	uint32_t message = 0;
	uint32_t when = 0;
	uint32_t where = 0;
	uint16_t modifiers = 0;
	(void)message; (void)when; (void)where; (void)modifiers;
	if (mem_mapped(guest_event_ptr, 16)) {
		what = ld16(guest_event_ptr + 0);
		message = ld32(guest_event_ptr + 2);
		when = ld32(guest_event_ptr + 6);
		where = ld32(guest_event_ptr + 10);
		modifiers = ld16(guest_event_ptr + 14);
	}

	/* Default: no item hit. */
	*item_out = 0;

	/* For mouse-down events, check if the click is in a dialog window. */
	if (what == 0x0001) {   /* mouseDown */
		for (int i = 0; i < CLASSIC_CARBON_MAX_DIALOGS; i++) {
			if (!g_carbon_dialogs[i].in_use) continue;
			NSWindow *window = g_carbon_dialogs[i].ns_window;
			if (!window) continue;
			/* Bring the clicked dialog to front. */
			[window makeKeyWindow];
			*item_out = 0;   /* no specific item clicked */
			break;
		}
	}

	/* Return the event unchanged (nullEvent or pass-through). */
	*d0_out = what;
	*a0_out = guest_event_ptr;
	return 0;
}

int classic_carbon_find_dialog_item(uint32_t guest_dialog_ptr,
                                    uint16_t event,
                                    uint16_t *item_out,
                                    uint32_t *item_handle_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!guest_dialog_ptr || !item_out || !item_handle_out) return -1;

	int slot = carbon_dialog_slot_by_guest(guest_dialog_ptr);
	if (slot < 0) return -1;

	/* No dialog items defined yet: return item 0 (OK) and NIL handle. */
	*item_out = 0;
	*item_handle_out = 0;
	return 0;
}

/* ------------------------------------------------------------------ */
/* Control Manager (Carbon front end). */

int classic_carbon_control_create(uint32_t guest_control_ptr,
                                  const char *title,
                                  int16_t top, int16_t left,
                                  int16_t bottom, int16_t right,
                                  int control_type) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (carbon_control_slot_by_guest(guest_control_ptr) >= 0) return -1;

	int slot = carbon_control_free_slot();
	if (slot < 0) return -1;

	/* Create an NSButton for button/checkbox controls. */
	NSRect frame = NSMakeRect((CGFloat)left, (CGFloat)top,
	                          (CGFloat)(right - left),
	                          (CGFloat)(bottom - top));
	NSButton *button = [[NSButton alloc] initWithFrame:frame];
	[button setTitle:title ? [NSString stringWithUTF8String:title] : @"Control"];

	switch (control_type) {
		case 0:   /* push button */
			[button setButtonType:NSButtonTypeMomentaryPushIn];
			break;
		case 1:   /* checkbox */
			[button setButtonType:NSButtonTypeSwitch];
			break;
		case 2:   /* radio button */
			[button setButtonType:NSButtonTypeRadio];
			break;
		default:
			[button setButtonType:NSButtonTypeMomentaryPushIn];
			break;
	}

	[button setTarget:nil];
	[button setAction:NULL];

	g_carbon_controls[slot].guest_ptr = guest_control_ptr;
	g_carbon_controls[slot].ns_control = button;
	g_carbon_controls[slot].in_use = 1;
	g_carbon_controls[slot].value = 0;
	g_carbon_controls[slot].min_val = 0;
	g_carbon_controls[slot].max_val = 1;

	return 0;
}

int classic_carbon_control_dispose(uint32_t guest_control_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	if (g_carbon_controls[slot].ns_control) {
		g_carbon_controls[slot].ns_control = nil;
	}
	g_carbon_controls[slot].in_use = 0;
	return 0;
}

int classic_carbon_control_show(uint32_t guest_control_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	if (g_carbon_controls[slot].ns_control) {
		[g_carbon_controls[slot].ns_control setHidden:NO];
	}
	return 0;
}

int classic_carbon_control_hide(uint32_t guest_control_ptr) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	if (g_carbon_controls[slot].ns_control) {
		[g_carbon_controls[slot].ns_control setHidden:YES];
	}
	return 0;
}

int classic_carbon_control_hilite(uint32_t guest_control_ptr, int16_t hilite) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	if (g_carbon_controls[slot].ns_control) {
		[g_carbon_controls[slot].ns_control setEnabled:hilite == 0];
	}
	return 0;
}

int classic_carbon_control_set_value(uint32_t guest_control_ptr, int16_t value) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	g_carbon_controls[slot].value = value;
	return 0;
}

int classic_carbon_control_get_value(uint32_t guest_control_ptr, int16_t *value_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!value_out) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	*value_out = g_carbon_controls[slot].value;
	return 0;
}

int classic_carbon_control_set_min(uint32_t guest_control_ptr, int16_t min_val) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	g_carbon_controls[slot].min_val = min_val;
	return 0;
}

int classic_carbon_control_get_min(uint32_t guest_control_ptr, int16_t *min_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!min_out) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	*min_out = g_carbon_controls[slot].min_val;
	return 0;
}

int classic_carbon_control_set_max(uint32_t guest_control_ptr, int16_t max_val) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	g_carbon_controls[slot].max_val = max_val;
	return 0;
}

int classic_carbon_control_get_max(uint32_t guest_control_ptr, int16_t *max_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!max_out) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	*max_out = g_carbon_controls[slot].max_val;
	return 0;
}

int classic_carbon_control_track(uint32_t guest_control_ptr, uint16_t *part_out) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	if (!part_out) return -1;
	int slot = carbon_control_slot_by_guest(guest_control_ptr);
	if (slot < 0) return -1;
	/* For now, return the control's value as the part code. */
	*part_out = g_carbon_controls[slot].value & 0xFF;
	return 0;
}

int classic_carbon_control_kill_all(void) {
	CARBON_HEADLESS_RETVAL(0);
	if (!g_carbon_inited) return -1;
	for (int i = 0; i < CLASSIC_CARBON_MAX_WINDOWS; i++) {
		if (g_carbon_controls[i].in_use) {
			g_carbon_controls[i].ns_control = nil;
			g_carbon_controls[i].in_use = 0;
		}
	}
	return 0;
}


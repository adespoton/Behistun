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

/* ------------------------------------------------------------------ */
/* Static state. */

static int g_carbon_inited = 0;
/* Flag: user pressed Command-Q. */
static volatile int g_quit_requested = 0;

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

	return g_quit_requested ? -1 : 0;
}

int classic_carbon_window_create(uint32_t guest_window_ptr,
                                 const char *title,
                                 int16_t top, int16_t left,
                                 int16_t bottom, int16_t right,
                                 int visible) {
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
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	[g_carbon_windows[slot].ns_window makeKeyAndOrderFront:nil];
	[NSApp activateIgnoringOtherApps:YES];
	return 0;
}

int classic_carbon_window_hide(uint32_t guest_window_ptr) {
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	[g_carbon_windows[slot].ns_window orderOut:nil];
	return 0;
}

int classic_carbon_window_set_title(uint32_t guest_window_ptr,
                                    const char *title) {
	if (!g_carbon_inited) return -1;
	int slot = carbon_window_slot_by_guest(guest_window_ptr);
	if (slot < 0) return -1;
	if (!title) return -1;
	NSString *titleStr = [NSString stringWithUTF8String:title];
	[g_carbon_windows[slot].ns_window setTitle:titleStr];
	return 0;
}

int classic_carbon_window_close(uint32_t guest_window_ptr) {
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
	if (!g_carbon_inited) return -1;
	/* AppKit draws the menu bar automatically. */
	return 0;
}

int classic_carbon_menu_create(int16_t menu_id, const char *title) {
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
	if (!g_carbon_inited) return -1;
	int slot = carbon_menu_slot_by_id(menu_id);
	if (slot < 0) return -1;
	NSMenu *menu = g_carbon_menus[slot].ns_menu;
	if (!menu) return -1;
	NSString *titleStr = title ? [NSString stringWithUTF8String:title] : @"Item";
	[menu addItemWithTitle:titleStr action:nil keyEquivalent:@""];
	return 0;
}

int classic_carbon_set_menubar(uint32_t menu_bar_ptr) {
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
	(void)modifiers;
	(void)key_code;
	return g_quit_requested ? 1 : 0;
}

int classic_carbon_quit_requested(void) {
	return g_quit_requested;
}

void classic_carbon_quit_reset(void) {
	g_quit_requested = 0;
}

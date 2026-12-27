/* test_classic3.c - Phase 3 tests for the classic68k subsystem.
 *
 * Tests:
 *   1. Resource fork parser: synthetic CODE 0 resource, cfrg detection
 *   2. Trap registry: lookup and classification of known traps
 *   3. Full classic run loop: synthetic CODE app that exits via ExitToShell
 *
 * All code is synthetic, hand-encoded; no copyrighted binaries or Apple
 * system files are used.
 */
#include "classic.h"
#include "resource_fork.h"
#include "trap_registry.h"
#include "classic_run.h"
#include "m68k.h"
#include "classic68k_bridge.h"

#include "ppcx.h"   /* mem_init, mem_alloc, mem_mapped, st32, st16, ld32, g_mem */

/* g_exe_path is defined in ppcx main.c (excluded from libppx.a). */
char g_exe_path[1024] = { 0 };

/* sr.o (speech) references SpeechRecognition globals unavailable in this SDK.
   Stub them out: the test never calls speech functions. */
void *srh_file = 0;
void *srh_live = 0;
void *srh_speak = 0;
void *srh_speaking = 0;
void *srh_status = 0;
void *srh_stop = 0;
void *srh_stop_speech = 0;

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); \
        g_failures++; \
    } else { \
        printf("ok: %s\n", msg); \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* Test 1: resource fork parser */

/* Build a minimal synthetic resource fork in memory.
   Layout:
     offset 0x0000: resource data area
       CODE 0 resource at 0x1000: 8 bytes (jump table entry)
     offset 0x1000: resource map
       type list: 1 type ('CODE'), 1 resource (ID 0)
   This is simplified but exercises the parser's type/id lookup.
*/
static uint8_t *build_synthetic_fork(size_t *out_len) {
	/* Write big-endian bytes directly into the buffer (not via ppcx st32,
	   which writes to g_mem).  Real Mac resource forks have the resource map
	   starting at offset 0x100 from the start of the fork. */
	size_t len = 0x4000;
	uint8_t *buf = calloc(1, len);
	if (!buf) return NULL;

	size_t map = 0x100;            /* resource map starts here (traditional) */
	size_t data_area = map + 0x1000; /* resource data at map+0x1000 = 0x1100 */
	size_t code0_data = data_area + 0x1000;   /* CODE 0 data at 0x2100 */

	/* Map header (16 bytes): all big-endian words.
	   +0x00: data offset = 0x1000 (data area at map+0x1000 = 0x1100)
	   +0x02: map self offset = 0x100
	   +0x04: next map handle = 0
	   +0x06: file ref num = 0
	   +0x08: attributes = 0
	   +0x0A: type list offset = 0x0010 (type list at map+0x10 = 0x110)
	   +0x0E: name list offset = 0
	*/
	buf[map + 0x00] = 0x00; buf[map + 0x01] = 0x00;
	buf[map + 0x02] = 0x10; buf[map + 0x03] = 0x00;   /* data offset = 0x00001000 */
	buf[map + 0x04] = 0x00; buf[map + 0x05] = 0x00;
	buf[map + 0x06] = 0x00; buf[map + 0x07] = 0x00;
	buf[map + 0x08] = 0x00; buf[map + 0x09] = 0x00;
	buf[map + 0x0A] = 0x00; buf[map + 0x0B] = 0x00;
	buf[map + 0x0C] = 0x00; buf[map + 0x0D] = 0x00;
	buf[map + 0x0E] = 0x00; buf[map + 0x0F] = 0x10;   /* type list offset = 0x0010 */

	/* Type list at map + 0x0010 = 0x110 */
	buf[map + 0x0010] = 0x00; buf[map + 0x0011] = 0x00;   /* ntypes-1 = 0 */
	/* Type entry at 0x112: type = 'CODE', nres-1 = 0, ref list offset = 0x0020 */
	buf[map + 0x0012] = 0x43; buf[map + 0x0013] = 0x4F;   /* 'CO' */
	buf[map + 0x0014] = 0x44; buf[map + 0x0015] = 0x45;   /* 'DE' */
	buf[map + 0x0016] = 0x00; buf[map + 0x0017] = 0x00;   /* nres-1 = 0 */
	buf[map + 0x0018] = 0x00; buf[map + 0x0019] = 0x20;   /* ref list offset = 0x0020 */

	/* Ref list at map + 0x0020 = 0x120: ID=0, name=-1, attrs=0,
	   data_offset = 0x1000 (from data area), handle = 0 */
	buf[map + 0x0020] = 0x00; buf[map + 0x0021] = 0x00;   /* ID = 0 */
	buf[map + 0x0022] = 0xFF; buf[map + 0x0023] = 0xFF;   /* name = -1 */
	buf[map + 0x0024] = 0x00; buf[map + 0x0025] = 0x00;   /* attrs = 0 */
	buf[map + 0x0026] = 0x00; buf[map + 0x0027] = 0x00;   /* data offset high */
	buf[map + 0x0028] = 0x10; buf[map + 0x0029] = 0x00;   /* data offset = 0x00001000 */
	buf[map + 0x002A] = 0x00; buf[map + 0x002B] = 0x00;   /* handle = 0 */
	buf[map + 0x002C] = 0x00; buf[map + 0x002D] = 0x00;

	/* CODE 0 data at 0x2100: 8 bytes (jump table entry for segment 0) */
	buf[code0_data + 0] = 0x4E; buf[code0_data + 1] = 0xF9;
	buf[code0_data + 2] = 0x00; buf[code0_data + 3] = 0x21;
	buf[code0_data + 4] = 0x00; buf[code0_data + 5] = 0x08;
	buf[code0_data + 6] = 0x00; buf[code0_data + 7] = 0x00;

	*out_len = len;
	return buf;
}

static int test_resource_fork(void) {
	printf("\n--- Test 1: resource fork parser ---\n");

	size_t len = 0;
	uint8_t *fork = build_synthetic_fork(&len);
	CHECK(fork != NULL, "synthetic fork allocated");

	struct classic_resource res;
	int rc = classic_resource_fork_find(fork, len, CLASSIC_RES_CODE, 0, &res, stderr);
	CHECK(rc == 0, "CODE 0 found in synthetic fork");
	if (rc == 0) {
		CHECK(res.type == CLASSIC_RES_CODE, "type is CODE");
		CHECK(res.id == 0, "ID is 0");
		CHECK(res.data_offset == 0x2100u, "data offset is 0x2100");
	}

	/* CODE 1 should not exist. */
	struct classic_resource res2;
	rc = classic_resource_fork_find(fork, len, CLASSIC_RES_CODE, 1, &res2, stderr);
	CHECK(rc != 0, "CODE 1 not found");

	/* cfrg should not be present. */
	int has_cfrg = classic_resource_fork_has_cfrg(fork, len, stderr);
	CHECK(has_cfrg == 0, "no cfrg in synthetic fork");

	free(fork);
	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 2: trap registry */

static int test_trap_registry(void) {
	printf("\n--- Test 2: trap registry ---\n");

	struct classic68k_trap_entry e;

	/* ExitToShell = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA9F4, &e) == 0, "ExitToShell in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "ExitToShell is CLASSIC");

	/* _Unimplemented = ABSENT */
	CHECK(classic68k_trap_lookup(0xA89F, &e) == 0, "_Unimplemented in registry");
	CHECK(e.status == CLASSIC68K_TRAP_ABSENT, "_Unimplemented is ABSENT");

	/* InitGraf = TODO */
	CHECK(classic68k_trap_lookup(0xA000, &e) == 0, "InitGraf in registry");
	CHECK(e.status == CLASSIC68K_TRAP_TODO, "InitGraf is TODO");

	/* Unknown trap = not found (-1) */
	CHECK(classic68k_trap_lookup(0xAFFF, &e) != 0, "unknown trap not found");

	/* Count should be non-zero. */
	CHECK(classic68k_trap_count() > 0, "registry has entries");

	/* Iteration works. */
	int found_exitshell = 0;
	for (size_t i = 0; i < classic68k_trap_count(); i++) {
		const struct classic68k_trap_entry *entry = classic68k_trap_at(i);
		if (entry && entry->word == 0xA9F4) found_exitshell = 1;
	}
	CHECK(found_exitshell, "ExitToShell found via iteration");

	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 3: full classic run loop with synthetic app that exits */

static int test_classic_run(void) {
	printf("\n--- Test 3: classic run loop (synthetic ExitToShell app with LoadSeg) ---\n");

	/* Enable trap tracing (CLASSIC68K_TRACE=traps). */
	setenv("CLASSIC68K_TRACE", "traps", 1);

	mem_init();

	/* CODE 0: jump table (8 bytes) + LoadSeg(0) + MOVE.L #42,D0 + ExitToShell + STOP.
	   CODE 0 at guest address 0x00200000.
	   Code at 0x200008:
	     20 3C 00 00 00 00   MOVE.L #0, D0      (seg ID 0 for LoadSeg)
	     A9 F0               LoadSeg            (handle -> A0)
	     20 3C 00 00 00 2A   MOVE.L #42, D0
	     A9 F4               ExitToShell
	   STOP = 0x4E72 (fallback)
	*/
	uint32_t code0_at = 0x00200000u;
	if (mem_alloc(code0_at, 0x1000, MEM_FIXED) != code0_at) {
		fprintf(stderr, "FAIL: cannot allocate CODE 0 at 0x%08x\n", code0_at);
		g_failures++;
		return g_failures;
	}

	/* Jump table entry (8 bytes): JMP absolute long to 0x200008 + padding
	   (not executed; PC starts at code entry 0x200008). */
	/* JMP absolute long: 0x4EF9 + 4-byte address */
	st32(code0_at + 0, 0x4EF90000u | ((code0_at + 8) >> 16));   /* opcode + high addr */
	st16(code0_at + 4, (uint16_t)(code0_at + 8));               /* low addr */
	st16(code0_at + 6, 0x0000u);                                /* padding */

	/* MOVE.L #0, D0 = 0x203C, then 32-bit immediate 0 (seg ID for LoadSeg) */
	st16(code0_at + 8, 0x203Cu);
	st32(code0_at + 10, 0x00000000u);
	/* LoadSeg = 0xA9F0 */
	st16(code0_at + 14, 0xA9F0u);
	/* MOVE.L #42, D0 = 0x203C, then 32-bit immediate 42 */
	st16(code0_at + 16, 0x203Cu);
	st32(code0_at + 18, 0x0000002Au);
	/* ExitToShell = 0xA9F4 */
	st16(code0_at + 22, 0xA9F4u);
	/* STOP = 0x4E72 (fallback) */
	st16(code0_at + 24, 0x4E72u);

	uint32_t code0_len = 26;

	/* Recognize the app (synthetic: we bypass file reading by constructing
	   the classic_app directly). */
	struct classic_app app;
	memset(&app, 0, sizeof(app));
	app.path = "/synthetic/test.app";
	app.code0_at = code0_at;
	app.code0_len = code0_len;
	app.jump_table_at = code0_at;
	app.a5_world_size = 0;
	app.stack_size = 0;
	app.is_24bit = 1;

	struct classic_launch l;
	if (classic_launch_prepare(&l, &app, stderr) != 0) {
		fprintf(stderr, "FAIL: classic_launch_prepare\n");
		g_failures++;
		return g_failures;
	}

	/* Set up the dispatch context with a bridge (no PPC functions). */
	classic68k_ppc_fn_t empty_fns[1];
	empty_fns[0].name = "none";
	empty_fns[0].fn = 0;
	empty_fns[0].nargs = 0;
	classic68k_bridge_t bridge;
	classic68k_bridge_init(&bridge, NULL, empty_fns, 1, 0x00600000u, 0x1000u);
	l.dispatch.bridge = &bridge;
	l.dispatch.cpu = NULL;

	/* Run: should hit LoadSeg, then ExitToShell, and exit cleanly. */
	int rc = classic_run(&l, stderr);
	CHECK(rc == 0, "app exits cleanly via ExitToShell");

	classic_launch_free(&l);
	return g_failures;
}

/* ------------------------------------------------------------------ */

int main(void) {
	int before = g_failures;
	if (test_resource_fork() != before) { /* failures added */ }
	if (test_trap_registry() != g_failures) { }
	if (test_classic_run() != g_failures) { }

	printf("\n=== %d failure(s) ===\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}

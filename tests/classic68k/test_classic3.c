/* test_classic3.c - Phase 3/4 tests for the classic68k subsystem.
 *
 * Tests:
 *   1. Resource fork parser: synthetic CODE 0 resource, cfrg detection
 *   2. Trap registry: lookup and classification of known traps
 *   3. Full classic run loop: synthetic CODE app that exits via ExitToShell
 *   4. Memory Manager: NewPtr/DisposePtr/NewHandle/DisposeHandle/HLock/HUnlock
 *   5. Resource Manager: GetResource/ReleaseResource/HomeResFile/CurResFile
 *   6. Trap Dispatcher: QuickDraw/Event Manager/Window Manager traps
 *   7. Tracing mode: CLASSIC68K_TRACE=traps enables trap logging and stats
 *
 * All code is synthetic, hand-encoded; no copyrighted binaries or Apple
 * system files are used.
 */
#include "classic.h"
#include "resource_fork.h"
#include "trap_registry.h"
#include "classic_run.h"
#include "classic_mem.h"
#include "classic_res.h"
#include "classic_qd.h"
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
/* Test 1: Resource fork parser */

static uint8_t *build_synthetic_fork(size_t *out_len) {
	size_t len = 0x4000;
	uint8_t *buf = calloc(1, len);
	if (!buf) return NULL;

	size_t map = 0x100;            /* resource map starts here (traditional) */
	size_t data_area = map + 0x1000; /* resource data at map+0x1000 = 0x1100 */
	size_t code0_data = data_area + 0x1000;   /* CODE 0 data at 0x2100 */

	/* Fork header at offset 0:
	   +0x00: u32 data offset (offset from fork start to data area = 0x1100)
	   +0x04: u32 map offset (offset from fork start to map = 0x100) */
	buf[0x00] = 0x00; buf[0x01] = 0x00; buf[0x02] = 0x11; buf[0x03] = 0x00;   /* data offset = 0x00001100 */
	buf[0x04] = 0x00; buf[0x05] = 0x00; buf[0x06] = 0x01; buf[0x07] = 0x00;   /* map offset = 0x00000100 */
	buf[0x08] = 0x00; buf[0x09] = 0x00; buf[0x0A] = 0x21; buf[0x0B] = 0x00;   /* data length = 0x2100 */
	buf[0x0C] = 0x00; buf[0x0D] = 0x00; buf[0x0E] = 0x01; buf[0x0F] = 0x00;   /* map length = 0x0100 */

	/* Map header at map=0x100 (standard Mac resource map layout):
	   +0x00: u32 data offset, +0x04: u32 map self offset,
	   +0x08: u32 next map, +0x0C: u32 map length,
	   +0x10: u32 next map handle, +0x14: u16 file ref,
	   +0x16: u16 attributes, +0x18: u16 type list offset,
	   +0x1A: u16 name list offset. */
	buf[map + 0x00] = 0x00; buf[map + 0x01] = 0x00; buf[map + 0x02] = 0x11; buf[map + 0x03] = 0x00;   /* data offset */
	buf[map + 0x04] = 0x00; buf[map + 0x05] = 0x00; buf[map + 0x06] = 0x01; buf[map + 0x07] = 0x00;   /* map self */
	buf[map + 0x08] = 0x00; buf[map + 0x09] = 0x00; buf[map + 0x0A] = 0x00; buf[map + 0x0B] = 0x00;   /* next map = 0 */
	buf[map + 0x0C] = 0x00; buf[map + 0x0D] = 0x00; buf[map + 0x0E] = 0x01; buf[map + 0x0F] = 0x00;   /* map length = 0x100 */
	buf[map + 0x18] = 0x00; buf[map + 0x19] = 0x1C;   /* type list offset = 0x001C */
	buf[map + 0x1A] = 0x00; buf[map + 0x1B] = 0x46;   /* name list offset = 0x0046 */

	/* Type list data starts at map + 0x1C = 0x11C: */
	buf[map + 0x1C] = 0x00; buf[map + 0x1D] = 0x00;   /* ntypes-1 = 0 */
	/* Type entry at map + 0x1E: type='CODE', nres-1=0, ref_list_offset=0x0020 */
	buf[map + 0x1E] = 0x43; buf[map + 0x1F] = 0x4F;   /* 'CO' */
	buf[map + 0x20] = 0x44; buf[map + 0x21] = 0x45;   /* 'DE' */
	buf[map + 0x22] = 0x00; buf[map + 0x23] = 0x00;   /* nres-1 = 0 */
	buf[map + 0x24] = 0x00; buf[map + 0x25] = 0x20;   /* ref list offset = 0x0020 */

	/* Ref list at type_list_start + 0x20 = 0x11C + 0x20 = 0x13C: */
	buf[map + 0x3C] = 0x00; buf[map + 0x3D] = 0x00;   /* ID = 0 */
	buf[map + 0x3E] = 0xFF; buf[map + 0x3F] = 0xFF;   /* name = -1 */
	buf[map + 0x40] = 0x00;                              /* attrs = 0 */
	buf[map + 0x41] = 0x00; buf[map + 0x42] = 0x10; buf[map + 0x43] = 0x00;  /* data offset = 0x001000 */
	buf[map + 0x44] = 0x00; buf[map + 0x45] = 0x00;   /* handle = 0 */
	buf[map + 0x46] = 0x00; buf[map + 0x47] = 0x00;   /* handle cont. */

	/* CODE 0 data at 0x2100: length (4 bytes) + CODE resource (8 bytes) */
	buf[code0_data + 0] = 0x00; buf[code0_data + 1] = 0x00;
	buf[code0_data + 2] = 0x00; buf[code0_data + 3] = 0x08;   /* length = 8 */
	buf[code0_data + 4] = 0x4E; buf[code0_data + 5] = 0xF9;   /* JMP to 0x2108 */
	buf[code0_data + 6] = 0x00; buf[code0_data + 7] = 0x21;
	buf[code0_data + 8] = 0x00; buf[code0_data + 9] = 0x08;   /* length = 8 */
	buf[code0_data + 10] = 0x00; buf[code0_data + 11] = 0x00; /* padding */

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
/* Test 2: Trap registry */

static int test_trap_registry(void) {
	printf("\n--- Test 2: trap registry ---\n");

	struct classic68k_trap_entry e;

	/* ExitToShell = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA9F4, &e) == 0, "ExitToShell in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "ExitToShell is CLASSIC");

	/* _Unimplemented = ABSENT */
	CHECK(classic68k_trap_lookup(0xA8BF, &e) == 0, "_Unimplemented in registry");
	CHECK(e.status == CLASSIC68K_TRAP_ABSENT, "_Unimplemented is ABSENT");

	/* InitGraf = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA000, &e) == 0, "InitGraf in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "InitGraf is CLASSIC");

	/* GetNextEvent = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA001, &e) == 0, "GetNextEvent in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "GetNextEvent is CLASSIC");

	/* NewHandle = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA9E2, &e) == 0, "NewHandle in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "NewHandle is CLASSIC");

	/* GetResource = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA9A0, &e) == 0, "GetResource in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "GetResource is CLASSIC");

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
/* Test 3: Classic run loop (synthetic ExitToShell app) */

static int test_classic_run(void) {
	printf("\n--- Test 3: classic run loop (synthetic ExitToShell app) ---\n");

	mem_init();

	uint32_t code0_at = 0x00200000u;
	if (mem_alloc(code0_at, 0x1000, MEM_FIXED) != code0_at) {
		fprintf(stderr, "FAIL: cannot allocate CODE 0 at 0x%08x\n", code0_at);
		g_failures++;
		return g_failures;
	}

	/* Jump table entry + MOVE.L #0,D0 + ExitToShell + STOP */
	st16(code0_at + 0, 0x4EF9u | ((code0_at + 8) >> 16));
	st16(code0_at + 4, (uint16_t)(code0_at + 8));
	st16(code0_at + 6, 0x0000u);
	st16(code0_at + 8, 0xA000u);   /* InitGraf */
	st16(code0_at + 10, 0xA9F4u);  /* ExitToShell */
	st16(code0_at + 12, 0x4E72u);  /* STOP */

	uint32_t code0_len = 14;

	struct classic_app app;
	memset(&app, 0, sizeof(app));
	app.path = "/synthetic/test.app";
	app.code0_at = code0_at;
	app.code0_len = code0_len;
	app.jump_table_at = code0_at;
	app.a5_world_size = 0;
	app.stack_size = 0;
	app.is_24bit = 1;
	app.fork_buf = NULL;
	app.fork_at = 0;

	struct classic_launch l;
	if (classic_launch_prepare(&l, &app, NULL, NULL, stderr) != 0) {
		fprintf(stderr, "FAIL: classic_launch_prepare\n");
		g_failures++;
		return g_failures;
	}

	classic68k_ppc_fn_t empty_fns[1];
	empty_fns[0].name = "none";
	empty_fns[0].fn = 0;
	empty_fns[0].nargs = 0;
	classic68k_bridge_t bridge;
	classic68k_bridge_init(&bridge, NULL, empty_fns, 1, 0x00600000u, 0x1000u);
	l.dispatch.bridge = &bridge;
	l.dispatch.cpu = NULL;

	int rc = classic_run(&l, stderr);
	CHECK(rc == 0, "app exits cleanly via ExitToShell");

	classic_launch_free(&l);
	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 4: Memory Manager */

static int test_memory_manager(void) {
	printf("\n--- Test 4: Memory Manager ---\n");

	if (classic_mem_init(0x00100000u, 0x00110000u) != 0) {
		fprintf(stderr, "FAIL: classic_mem_init\n");
		g_failures++;
		return g_failures;
	}

	m68k_regs_t r;
	memset(&r, 0, sizeof(r));
	if (classic_mem_newptr(&r, 100) != 0) {
		fprintf(stderr, "FAIL: classic_mem_newptr\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "NewPtr: noErr in D0");
	CHECK(r.a[0] != 0, "NewPtr: non-NIL address in A0");
	uint32_t ptr = r.a[0];
	CHECK(classic_mem_alloc_size(ptr) == 100, "NewPtr: allocation size recorded");

	memset(&r, 0, sizeof(r));
	if (classic_mem_newptr(&r, 200) != 0) {
		fprintf(stderr, "FAIL: classic_mem_newptr #2\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.a[0] != ptr, "NewPtr: second allocation at different address");
	uint32_t ptr2 = r.a[0];

	memset(&r, 0, sizeof(r));
	r.a[0] = ptr;
	if (classic_mem_disposptr(&r, ptr) != 0) {
		fprintf(stderr, "FAIL: classic_mem_disposptr\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "DisposePtr: noErr in D0");

	memset(&r, 0, sizeof(r));
	if (classic_mem_newhandle(&r, 512) != 0) {
		fprintf(stderr, "FAIL: classic_mem_newhandle\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "NewHandle: noErr in D0");
	CHECK(r.a[0] != 0, "NewHandle: non-NIL handle in A0");
	uint32_t handle = r.a[0];

	uint32_t data_addr = 0;
	if (classic_mem_resolve_handle(handle, &data_addr) != 0) {
		fprintf(stderr, "FAIL: classic_mem_resolve_handle\n");
		g_failures++;
		return g_failures;
	}
	CHECK(data_addr != 0, "NewHandle: data address resolved from handle");

	memset(&r, 0, sizeof(r));
	r.a[0] = handle;
	if (classic_mem_hlock(&r, handle) != 0) {
		fprintf(stderr, "FAIL: classic_mem_hlock\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "HLock: noErr in D0");

	memset(&r, 0, sizeof(r));
	r.a[0] = handle;
	if (classic_mem_hunlock(&r, handle) != 0) {
		fprintf(stderr, "FAIL: classic_mem_hunlock\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "HUnlock: noErr in D0");

	memset(&r, 0, sizeof(r));
	r.a[0] = handle;
	if (classic_mem_disposhandle(&r, handle) != 0) {
		fprintf(stderr, "FAIL: classic_mem_disposhandle\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "DisposeHandle: noErr in D0");

	memset(&r, 0, sizeof(r));
	r.a[0] = ptr2;
	if (classic_mem_disposptr(&r, ptr2) != 0) {
		fprintf(stderr, "FAIL: classic_mem_disposptr #2\n");
		g_failures++;
		return g_failures;
	}
	CHECK(r.d[0] == 0, "DisposePtr #2: noErr in D0");

	memset(&r, 0, sizeof(r));
	r.a[0] = 0xDEADBEEFu;
	if (classic_mem_disposhandle(&r, 0xDEADBEEFu) == 0) {
		CHECK(r.d[0] != 0, "DisposeHandle: error for invalid handle");
	}

	memset(&r, 0, sizeof(r));
	r.a[0] = 0xDEADBEEFu;
	if (classic_mem_disposptr(&r, 0xDEADBEEFu) == 0) {
		CHECK(r.d[0] != 0, "DisposePtr: error for invalid pointer");
	}

	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 5: Resource Manager */

static int test_resource_manager(void) {
	printf("\n--- Test 5: Resource Manager ---\n");

	m68k_regs_t r;

	if (classic_mem_init(0x00100000u, 0x00110000u) != 0) {
		fprintf(stderr, "FAIL: classic_mem_init\n");
		g_failures++;
		return g_failures;
	}

	/* Map the heap pages so Resource Manager can write resource data. */
	if (!mem_mapped(0x00100000u, 0x0010000u)) {
		if (mem_alloc(0x00100000u, 0x0010000u, MEM_FIXED) != 0x00100000u) {
			fprintf(stderr, "FAIL: cannot map heap pages\n");
			g_failures++;
			return g_failures;
		}
	}

	size_t fork_len = 0;
	uint8_t *fork = build_synthetic_fork(&fork_len);
	CHECK(fork != NULL, "synthetic fork allocated");

	struct classic_app app;
	memset(&app, 0, sizeof(app));
	app.path = "/synthetic/test.app";
	app.code0_at = 0x2100u;
	app.code0_len = 14u;
	app.jump_table_at = 0x2100u;
	app.a5_world_size = 0;
	app.stack_size = 0;
	app.is_24bit = 1;
	app.fork_buf = fork;
	app.fork_at = 0x100u;
	app.fork_len = fork_len;

	classic_res_init(app.fork_at, app.fork_len, app.fork_buf);

	struct classic_resource res;
	if (classic_resource_fork_find(fork, fork_len, CLASSIC_RES_CODE, 0, &res, stderr) != 0) {
		fprintf(stderr, "FAIL: CODE 0 not found in synthetic fork\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}

	m68k_regs_t rr;
	memset(&rr, 0, sizeof(rr));
	rr.d[0] = CLASSIC_RES_CODE;   /* type = 'CODE' */
	rr.d[1] = 0;                  /* ID = 0 */
	if (classic_res_getresource(&rr, CLASSIC_RES_CODE, 0) != 0) {
		fprintf(stderr, "FAIL: classic_res_getresource\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(rr.d[0] == 0, "GetResource: noErr in D0");
	CHECK(rr.a[0] != 0, "GetResource: non-NIL handle in A0");
	uint32_t code_handle = rr.a[0];

	memset(&r, 0, sizeof(r));
	r.a[0] = code_handle;
	if (classic_res_homeresfile(&r, code_handle) != 0) {
		fprintf(stderr, "FAIL: classic_res_homeresfile\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 1, "HomeResFile: refnum 1 in D0");

	memset(&r, 0, sizeof(r));
	if (classic_res_curresfile(&r) != 0) {
		fprintf(stderr, "FAIL: classic_res_curresfile\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 1, "CurResFile: refnum 1 in D0");

	memset(&r, 0, sizeof(r));
	r.d[0] = CLASSIC_RES_CODE;
	if (classic_res_countresources(&r, CLASSIC_RES_CODE) != 0) {
		fprintf(stderr, "FAIL: classic_res_countresources\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] >= 1, "CountResources: at least 1 CODE resource");

	memset(&r, 0, sizeof(r));
	r.a[0] = code_handle;
	if (classic_res_releaseresource(&r, code_handle) != 0) {
		fprintf(stderr, "FAIL: classic_res_releaseresource\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 0, "ReleaseResource: noErr in D0");

	memset(&r, 0, sizeof(r));
	r.d[0] = CLASSIC_RES_CODE;
	r.d[1] = 999;   /* non-existent ID */
	if (classic_res_getresource(&r, CLASSIC_RES_CODE, 999) != 0) {
		fprintf(stderr, "FAIL: classic_res_getresource (non-existent)\n");
		g_failures++;
		classic_res_shutdown();
		free(fork);
		return g_failures;
	}
	CHECK(r.a[0] == 0, "GetResource: NIL handle for non-existent resource");

	classic_res_shutdown();
	free(fork);
	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 6: Trap Dispatcher */

static int test_trap_dispatcher(void) {
	printf("\n--- Test 6: Trap Dispatcher ---\n");

	if (classic_mem_init(0x00100000u, 0x00110000u) != 0) {
		fprintf(stderr, "FAIL: classic_mem_init\n");
		g_failures++;
		return g_failures;
	}

	m68k_regs_t regs;
	memset(&regs, 0, sizeof(regs));
	regs.pc = 0x00200000u;
	regs.a[5] = 0x00200008u;   /* A5 */

	struct classic_dispatch_ctx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.m68k = &regs;
	ctx.launch = NULL;

	enum classic_dispatch_result result;

	if (classic_dispatch_trap(&ctx, 0xA000u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap InitGraf\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "InitGraf: dispatch OK");
	CHECK(regs.d[0] == 0, "InitGraf: D0 = 0");

	regs.a[0] = 0x00101000u;   /* event record address */
	if (!mem_mapped(regs.a[0], 2)) mem_alloc(regs.a[0], 2, MEM_FIXED);
	if (classic_dispatch_trap(&ctx, 0xA001u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetNextEvent\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "GetNextEvent: dispatch OK");
	CHECK(regs.d[0] == 0, "GetNextEvent: D0 = 0");
	CHECK(ld16(regs.a[0]) == 0, "GetNextEvent: event code = nullEvent");

	if (classic_dispatch_trap(&ctx, 0xA016u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap TickCount\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "TickCount: dispatch OK");

	regs.a[0] = 0x00102000u;
	if (classic_dispatch_trap(&ctx, 0xA006u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap SetPort\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "SetPort: dispatch OK");
	CHECK(ld32(0x0120u) == 0x00102000u, "SetPort: JGrafPort set");

	if (classic_dispatch_trap(&ctx, 0xA007u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetPort\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "GetPort: dispatch OK");
	CHECK(regs.a[0] == 0x00102000u, "GetPort: A0 = JGrafPort");

	if (classic_dispatch_trap(&ctx, 0xA9F4u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap ExitToShell\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_EXIT, "ExitToShell: dispatch EXIT");

	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 7: Tracing mode */

static int test_tracing(void) {
	printf("\n--- Test 7: Tracing Mode ---\n");

	setenv("CLASSIC68K_TRACE", "traps", 1);
	classic68k_trace_traps = 1;

	/* mem_init() was already called by Test 3; do not call it again
	   (a second call re-mmaps g_mem and invalidates prior mappings). */

	uint32_t code0_at = 0x00200000u;
	if (mem_alloc(code0_at, 0x1000, MEM_FIXED) != code0_at) {
		fprintf(stderr, "FAIL: cannot allocate CODE 0\n");
		g_failures++;
		return g_failures;
	}

	st16(code0_at + 0, 0x4EF9u | ((code0_at + 8) >> 16));
	st16(code0_at + 4, (uint16_t)(code0_at + 8));
	st16(code0_at + 6, 0x0000u);
	st16(code0_at + 8, 0xA000u);   /* InitGraf */
	st16(code0_at + 10, 0xA9F4u);  /* ExitToShell */
	st16(code0_at + 12, 0x4E72u);  /* STOP */

	uint32_t code0_len = 14;

	struct classic_app app;
	memset(&app, 0, sizeof(app));
	app.path = "/synthetic/trace_test.app";
	app.code0_at = code0_at;
	app.code0_len = code0_len;
	app.jump_table_at = code0_at;
	app.a5_world_size = 0;
	app.stack_size = 0;
	app.is_24bit = 1;
	app.fork_buf = NULL;
	app.fork_at = 0;

	struct classic_launch l;
	if (classic_launch_prepare(&l, &app, NULL, NULL, stderr) != 0) {
		fprintf(stderr, "FAIL: classic_launch_prepare\n");
		g_failures++;
		return g_failures;
	}

	classic68k_ppc_fn_t empty_fns[1];
	empty_fns[0].name = "none";
	empty_fns[0].fn = 0;
	empty_fns[0].nargs = 0;
	classic68k_bridge_t bridge;
	classic68k_bridge_init(&bridge, NULL, empty_fns, 1, 0x00600000u, 0x1000u);
	l.dispatch.bridge = &bridge;
	l.dispatch.cpu = NULL;

	int rc = classic_run(&l, stderr);
	CHECK(rc == 0, "traced app exits cleanly");

	CHECK(classic68k_trap_stat_count() >= 1, "trap stats recorded");

	classic68k_trace_dump(stderr);

	classic_launch_free(&l);

	setenv("CLASSIC68K_TRACE", "", 1);
	classic68k_trace_traps = 0;

	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 8: QuickDraw / Window / Event vertical slice */

static int test_quickdraw_window_event(void) {
	printf("\n--- Test 8: QuickDraw / Window / Event vertical slice ---\n");

	if (classic_mem_init(0x00100000u, 0x00110000u) != 0) {
		fprintf(stderr, "FAIL: classic_mem_init\n");
		g_failures++;
		return g_failures;
	}

	/* Map pages for event queue and window data. */
	if (!mem_mapped(0x00200000u, 0x10000u)) {
		if (mem_alloc(0x00200000u, 0x10000u, MEM_FIXED) != 0x00200000u) {
			fprintf(stderr, "FAIL: cannot map QD pages\n");
			g_failures++;
			return g_failures;
		}
	}
	if (!mem_mapped(0x00100000u, 0x1000u)) {
		if (mem_alloc(0x00100000u, 0x1000u, MEM_FIXED) != 0x00100000u) {
			fprintf(stderr, "FAIL: cannot map window data pages\n");
			g_failures++;
			return g_failures;
		}
	}

	m68k_regs_t regs;
	memset(&regs, 0, sizeof(regs));
	regs.pc = 0x00200000u;
	regs.a[5] = 0x00200008u;   /* A5 */

	struct classic_dispatch_ctx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.m68k = &regs;
	ctx.launch = NULL;

	enum classic_dispatch_result result;

	/* InitGraf. */
	if (classic_dispatch_trap(&ctx, 0xA000u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap InitGraf\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "InitGraf: dispatch OK");
	CHECK(regs.d[0] == 0, "InitGraf: D0 = 0");

	/* NewWindow: A0 = storage (0 = allocate), D0 = bounds ptr, D1 = title ptr,
	   D2 = visible (1), D3 = procID. */
	uint32_t bounds_ptr = 0x00100000u;
	uint32_t title_ptr = 0x00100010u;
	st16(bounds_ptr + 0, 10);   /* top */
	st16(bounds_ptr + 2, 20);   /* left */
	st16(bounds_ptr + 4, 110);  /* bottom */
	st16(bounds_ptr + 6, 220);  /* right */
	st8(title_ptr + 0, 5);      /* Pascal string length */
	st8(title_ptr + 1, 'T');
	st8(title_ptr + 2, 'e');
	st8(title_ptr + 3, 's');
	st8(title_ptr + 4, 't');

	regs.a[0] = 0;              /* storage = 0 (allocate) */
	regs.d[0] = bounds_ptr;
	regs.d[1] = title_ptr;
	regs.d[2] = 1;              /* visible */
	regs.d[3] = 0;              /* procID */
	if (classic_dispatch_trap(&ctx, 0xA913u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap NewWindow\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "NewWindow: dispatch OK");
	CHECK(regs.d[0] == 0, "NewWindow: noErr in D0");
	CHECK(regs.a[0] != 0, "NewWindow: non-NIL window pointer in A0");
	uint32_t window = regs.a[0];

	/* ShowWindow. */
	regs.a[0] = window;
	if (classic_dispatch_trap(&ctx, 0xA950u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap ShowWindow\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "ShowWindow: dispatch OK");

	/* SelectWindow (make front). */
	regs.a[0] = window;
	if (classic_dispatch_trap(&ctx, 0xA93Cu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap SelectWindow\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "SelectWindow: dispatch OK");

	/* GetWTitle: A0 = window, D0 = title buffer. */
	uint32_t title_buf = 0x00100100u;
	if (!mem_mapped(title_buf, 32)) mem_alloc(title_buf, 32, MEM_FIXED);
	regs.a[0] = window;
	regs.d[0] = title_buf;
	if (classic_dispatch_trap(&ctx, 0xA953u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetWTitle\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "GetWTitle: dispatch OK");
	CHECK(ld8(title_buf) == 5, "GetWTitle: title length = 5");
	char title[6] = {0};
	for (int i = 0; i < 5; i++) title[i] = (char)ld8(title_buf + 1 + i);
	CHECK(strcmp(title, "Test") == 0, "GetWTitle: title = 'Test'");

	/* SetWTitle: A0 = window, D0 = new title ptr. */
	uint32_t new_title_ptr = 0x00100200u;
	st8(new_title_ptr + 0, 4);
	st8(new_title_ptr + 1, 'N');
	st8(new_title_ptr + 2, 'e');
	st8(new_title_ptr + 3, 'w');
	st8(new_title_ptr + 4, '!');
	if (!mem_mapped(new_title_ptr, 5)) mem_alloc(new_title_ptr, 5, MEM_FIXED);
	regs.a[0] = window;
	regs.d[0] = new_title_ptr;
	if (classic_dispatch_trap(&ctx, 0xA951u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap SetWTitle\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "SetWTitle: dispatch OK");

	/* Verify title changed. */
	regs.a[0] = window;
	regs.d[0] = title_buf;
	if (classic_dispatch_trap(&ctx, 0xA953u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetWTitle (after set)\n");
		g_failures++;
		return g_failures;
	}
	CHECK(ld8(title_buf) == 4, "SetWTitle: title length = 4");
	char newtitle[5] = {0};
	for (int i = 0; i < 4; i++) newtitle[i] = (char)ld8(title_buf + 1 + i);
	CHECK(strcmp(newtitle, "New!") == 0, "SetWTitle: title = 'New!'");

	/* DrawString: A0 = Pascal string. */
	uint32_t draw_str_ptr = 0x00100300u;
	st8(draw_str_ptr + 0, 11);
	st8(draw_str_ptr + 1, 'H');
	st8(draw_str_ptr + 2, 'e');
	st8(draw_str_ptr + 3, 'l');
	st8(draw_str_ptr + 4, 'l');
	st8(draw_str_ptr + 5, 'o');
	st8(draw_str_ptr + 6, ' ');
	st8(draw_str_ptr + 7, 'W');
	st8(draw_str_ptr + 8, 'o');
	st8(draw_str_ptr + 9, 'r');
	st8(draw_str_ptr + 10, 'l');
	st8(draw_str_ptr + 11, 'd');
	if (!mem_mapped(draw_str_ptr, 12)) mem_alloc(draw_str_ptr, 12, MEM_FIXED);
	regs.a[0] = draw_str_ptr;
	if (classic_dispatch_trap(&ctx, 0xA00Fu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap DrawString\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "DrawString: dispatch OK");

	/* DrawChar: D0 = character 'X'. */
	regs.d[0] = 'X';
	if (classic_dispatch_trap(&ctx, 0xA8DDu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap DrawChar\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "DrawChar: dispatch OK");

	/* DrawText: A0 = text, D0 = length. */
	uint32_t text_ptr = 0x00100400u;
	st8(text_ptr + 0, 'A');
	st8(text_ptr + 1, 'B');
	st8(text_ptr + 2, 'C');
	if (!mem_mapped(text_ptr, 3)) mem_alloc(text_ptr, 3, MEM_FIXED);
	regs.a[0] = text_ptr;
	regs.d[0] = 3;
	if (classic_dispatch_trap(&ctx, 0xA8DEu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap DrawText\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "DrawText: dispatch OK");

	/* GetNextEvent with empty queue -> nullEvent. */
	regs.a[0] = 0x00105000u;   /* event record address */
	if (!mem_mapped(regs.a[0], EVT_RECORD_SIZE)) mem_alloc(regs.a[0], EVT_RECORD_SIZE, MEM_FIXED);
	if (classic_dispatch_trap(&ctx, 0xA001u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetNextEvent\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "GetNextEvent: dispatch OK");
	CHECK(regs.d[0] == EVT_NULL, "GetNextEvent: nullEvent (D0 = 0)");

	/* Post a mouse-down event, then GetNextEvent should return it. */
	if (classic_qd_post_event(EVT_MOUSE_DOWN, 0x00010002u, 12345u,
		0x000A000Bu, 0x0000u) != 0) {
		fprintf(stderr, "FAIL: classic_qd_post_event\n");
		g_failures++;
		return g_failures;
	}
	if (classic_dispatch_trap(&ctx, 0xA001u, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap GetNextEvent (posted)\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "GetNextEvent (posted): dispatch OK");
	CHECK(regs.d[0] == EVT_MOUSE_DOWN, "GetNextEvent: mouseDown event code");
	CHECK(ld32(regs.a[0] + EVT_MESSAGE) == 0x00010002u, "GetNextEvent: message");
	CHECK(ld32(regs.a[0] + EVT_WHEN) == 12345u, "GetNextEvent: when");

	/* HideWindow. */
	regs.a[0] = window;
	if (classic_dispatch_trap(&ctx, 0xA93Bu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap HideWindow\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "HideWindow: dispatch OK");

	/* CloseWindow. */
	regs.a[0] = window;
	if (classic_dispatch_trap(&ctx, 0xA93Eu, &result) != 0) {
		fprintf(stderr, "FAIL: classic_dispatch_trap CloseWindow\n");
		g_failures++;
		return g_failures;
	}
	CHECK(result == CLASSIC_DISPATCH_OK, "CloseWindow: dispatch OK");

	return g_failures;
}

/* ------------------------------------------------------------------ */
/* Test 8: 68k opcode decode regressions (immediate sizing, LINK, UNLK) */

static int test_cpu_opcodes(void) {
	uint32_t base = 0x00400000u;
	if (!mem_mapped(base, 0x1000u) &&
	    mem_alloc(base, 0x1000u, MEM_FIXED) != base) {
		fprintf(stderr, "FAIL: cannot map CPU test page\n");
		g_failures++;
		return g_failures;
	}
	m68k_regs_t *r = m68k_create(M68K_MODEL_68000, 0, M68K_ADDR_24);
	if (!r) { g_failures++; return g_failures; }

	/* CMPI.W #2,D7: 4 bytes, sets Z when D7 == 2. */
	st16(base + 0, 0x0C47u); st16(base + 2, 0x0002u);
	r->pc = base; r->d[7] = 2;
	r->ninsn = 0;
	m68k_run(r, 1);
	CHECK(r->pc == base + 4, "CMPI.W advances 4 bytes");
	CHECK((r->sr & 0x04u) != 0, "CMPI.W sets Z on equal");

	/* ORI.B #$FF,D0: 4 bytes (word-aligned immediate). */
	st16(base + 0, 0x0000u); st8(base + 2, 0xFFu);
	r->pc = base; r->d[0] = 0;
	r->ninsn = 0;
	m68k_run(r, 1);
	CHECK(r->pc == base + 4, "ORI.B advances 4 bytes (aligned)");
	CHECK((r->d[0] & 0xFFu) == 0xFFu, "ORI.B result");

	/* LINK A6,#-8 followed by UNLK A6. */
	st16(base + 0, 0x4E56u); st16(base + 2, (uint16_t)-8);
	st16(base + 4, 0x4E5Eu);
	r->pc = base; r->a[6] = base + 0x800u; r->a[7] = base + 0x800u;
	r->ssp = r->usp = r->a[7];
	r->ninsn = 0;
	m68k_run(r, 1);
	CHECK(r->pc == base + 4 && r->a[7] == base + 0x7F4u &&
	      r->a[6] == base + 0x7FCu, "LINK A6,#-8");
	r->ninsn = 0;
	m68k_run(r, 1);
	CHECK(r->pc == base + 6 && r->a[7] == base + 0x800u &&
	      r->a[6] == base + 0x800u, "UNLK A6 restores SP/A6 and advances PC");

	m68k_destroy(r);
	return g_failures;
}

/* ------------------------------------------------------------------ */

int main(void) {
	int before = g_failures;
	if (test_resource_fork() != before) {}
	if (test_trap_registry() != g_failures) {}
	if (test_classic_run() != g_failures) {}
	if (test_memory_manager() != g_failures) {}
	if (test_resource_manager() != g_failures) {}
	if (test_trap_dispatcher() != g_failures) {}
	if (test_quickdraw_window_event() != g_failures) {}
	if (test_tracing() != g_failures) {}
	if (test_cpu_opcodes() != g_failures) {}

	printf("\n=== %d failure(s) ===\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}

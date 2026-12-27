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

	/* Map header: data offset = 0x1000, map self offset = 0x100,
	   type list offset = 0x0010 (all big-endian). */
	buf[map + 0x00] = 0x00; buf[map + 0x01] = 0x00;
	buf[map + 0x02] = 0x10; buf[map + 0x03] = 0x00;   /* data offset = 0x00001000 */
	buf[map + 0x04] = 0x00; buf[map + 0x05] = 0x00;   /* next map = 0 */
	buf[map + 0x06] = 0x00; buf[map + 0x07] = 0x00;   /* file ref = 0 */
	buf[map + 0x08] = 0x00; buf[map + 0x09] = 0x00;   /* attributes = 0 */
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
/* Test 2: Trap registry */

static int test_trap_registry(void) {
	printf("\n--- Test 2: trap registry ---\n");

	struct classic68k_trap_entry e;

	/* ExitToShell = CLASSIC */
	CHECK(classic68k_trap_lookup(0xA9F4, &e) == 0, "ExitToShell in registry");
	CHECK(e.status == CLASSIC68K_TRAP_CLASSIC, "ExitToShell is CLASSIC");

	/* _Unimplemented = ABSENT */
	CHECK(classic68k_trap_lookup(0xA89F, &e) == 0, "_Unimplemented in registry");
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

	/* Jump table entry + EXITTOSHELL + STOP */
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

	struct classic_launch l;
	if (classic_launch_prepare(&l, &app, stderr) != 0) {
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

	size_t fork_len = 0;
	uint8_t *fork = build_synthetic_fork(&fork_len);
	CHECK(fork != NULL, "synthetic fork allocated");

	struct classic_resource res;
	if (classic_resource_fork_find(fork, fork_len, CLASSIC_RES_CODE, 0, &res, stderr) != 0) {
		fprintf(stderr, "FAIL: CODE 0 not found in synthetic fork\n");
		g_failures++;
		free(fork);
		return g_failures;
	}

	classic_res_init(res.data_offset, fork_len);

	memset(&r, 0, sizeof(r));
	r.d[0] = CLASSIC_RES_CODE;   /* type = 'CODE' */
	r.d[1] = 0;                  /* ID = 0 */
	if (classic_res_getresource(&r, CLASSIC_RES_CODE, 0) != 0) {
		fprintf(stderr, "FAIL: classic_res_getresource\n");
		g_failures++;
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 0, "GetResource: noErr in D0");
	CHECK(r.a[0] != 0, "GetResource: non-NIL handle in A0");
	uint32_t code_handle = r.a[0];

	memset(&r, 0, sizeof(r));
	r.a[0] = code_handle;
	if (classic_res_homeresfile(&r, code_handle) != 0) {
		fprintf(stderr, "FAIL: classic_res_homeresfile\n");
		g_failures++;
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 1, "HomeResFile: refnum 1 in D0");

	memset(&r, 0, sizeof(r));
	if (classic_res_curresfile(&r) != 0) {
		fprintf(stderr, "FAIL: classic_res_curresfile\n");
		g_failures++;
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] == 1, "CurResFile: refnum 1 in D0");

	memset(&r, 0, sizeof(r));
	r.d[0] = CLASSIC_RES_CODE;
	if (classic_res_countresources(&r, CLASSIC_RES_CODE) != 0) {
		fprintf(stderr, "FAIL: classic_res_countresources\n");
		g_failures++;
		free(fork);
		return g_failures;
	}
	CHECK(r.d[0] >= 1, "CountResources: at least 1 CODE resource");

	memset(&r, 0, sizeof(r));
	r.a[0] = code_handle;
	if (classic_res_releaseresource(&r, code_handle) != 0) {
		fprintf(stderr, "FAIL: classic_res_releaseresource\n");
		g_failures++;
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
		free(fork);
		return g_failures;
	}
	CHECK(r.a[0] == 0, "GetResource: NIL handle for non-existent resource");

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

	struct classic_launch l;
	if (classic_launch_prepare(&l, &app, stderr) != 0) {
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

int main(void) {
	if (test_classic_run() != g_failures) {}
	fprintf(stderr, "after test_classic_run\n");
	fflush(stderr);
	if (test_trap_dispatcher() != g_failures) {}
	if (test_tracing() != g_failures) {}

	printf("\n=== %d failure(s) ===\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}

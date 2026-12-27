/* classic.c - classic CODE application recognition (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Recognises a pure 68000 CODE-resource classic Mac application: a file whose
 * resource fork contains CODE 0 and no cfrg/PEF container.  For the initial
 * profile this is a headless 128K-era-style app: CODE 0 + jump table, no GUI.
 *
 * Reads the resource fork from disk via macOS's O_FORK mechanism (the
 * standard way to access a file's resource fork on modern macOS without
 * bundling or extracting Apple system files).
 */
#include "classic.h"
#include "resource_fork.h"
#include "trap_registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

/* Trace mode: set by the CLASSIC68K_TRACE environment variable ("traps").
   When enabled, every trap dispatch is logged in Systemless-compatible format:
     [TRAP] <name> pc=$<pc> a5=$<a5> */
int classic68k_trace_traps = 0;

/* Trap name lookup for trace output. */
static const char *trap_name(uint16_t word) {
	struct classic68k_trap_entry e;
	if (classic68k_trap_lookup(word, &e) == 0) return e.name;
	switch (word) {
	case 0xA9F0: return "LoadSeg";
	case 0xA9F1: return "UnloadSeg";
	case 0xA9F4: return "ExitToShell";
	case 0xA9F5: return "GetAppParms";
	case 0xA9F6: return "InitUtil";
	default: return "?";
	}
}

void classic68k_trace_trap(uint16_t trap_word, const m68k_regs_t *r) {
	if (!classic68k_trace_traps) return;
	fprintf(stderr, "[TRAP] %s pc=$%08x a5=$%08x\n",
		trap_name(trap_word), r->pc, r->a[5]);
	classic68k_trap_stat_record(trap_word, r->pc);
}

int classic_recognise_app(struct classic_app *app, const char *path, FILE *err) {
	if (!app || !path) return CLASSIC_ERR_FAILURE;
	memset(app, 0, sizeof(*app));

	/* Trace mode: CLASSIC68K_TRACE=traps enables per-trap logging. */
	classic68k_trace_traps = (getenv("CLASSIC68K_TRACE") != NULL
		&& strcmp(getenv("CLASSIC68K_TRACE"), "traps") == 0);

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot open file\n", path);
		return CLASSIC_ERR_FAILURE;
	}

	/* On macOS, a file's resource fork is at "path/..namedfork/rsrc".
	   Try that first; fall back to the data fork (which will not contain
	   resources and thus will not be recognised as classic). */
	char rpath[4096];
	int rfd = -1;
	int n = snprintf(rpath, sizeof rpath, "%s/..namedfork/rsrc", path);
	if (n > 0 && (size_t)n < sizeof rpath) {
		rfd = open(rpath, O_RDONLY);
	}
	if (rfd < 0) rfd = fd;

	/* Read the entire fork into memory for parsing. */
	uint8_t *buf = NULL;
	size_t len = 0;
	if (rfd >= 0) {
		off_t size = lseek(rfd, 0, SEEK_END);
		if (size < 0) size = lseek(fd, 0, SEEK_END);
		if (size > 0 && size < (1u << 24)) {
			len = (size_t)size;
			buf = malloc(len);
			if (buf) {
				lseek(rfd, 0, SEEK_SET);
				ssize_t rd = read(rfd, buf, len);
				if (rd < 0 || (size_t)rd != len) { free(buf); buf = NULL; len = 0; }
			}
		}
	}
	if (rfd != fd) close(rfd);
	close(fd);

	if (!buf || len == 0) {
		free(buf);
		/* No resource fork: not a classic CODE application. */
		return CLASSIC_NOT_CLASSIC;
	}

	/* Check for cfrg: a PEF/CFM container means this is not a pure CODE app. */
	int has_cfrg = classic_resource_fork_has_cfrg(buf, len, err);
	if (has_cfrg < 0) { free(buf); return CLASSIC_ERR_FAILURE; }
	if (has_cfrg) {
		free(buf);
		return CLASSIC_NOT_CLASSIC;   /* CFM/PEF: handled by the CFM path */
	}

	/* Find CODE 0. */
	struct classic_resource res;
	if (classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, 0, &res, err) != 0) {
		free(buf);
		return CLASSIC_NOT_CLASSIC;   /* no CODE 0: not a classic CODE app */
	}

	/* CODE 0's first longword (big-endian) is the jump table offset; the
	   total length is the resource's declared length.  Our parser sets
	   data_length to a sentinel when unknown; the jump table offset tells
	   us where executable code starts. */
	uint32_t jump_table_at = 0;
	if (res.data_offset + 4 <= len) {
		jump_table_at = ((uint32_t)buf[res.data_offset] << 24) |
		                ((uint32_t)buf[res.data_offset + 1] << 16) |
		                ((uint32_t)buf[res.data_offset + 2] << 8) |
		                (uint32_t)buf[res.data_offset + 3];
	}

	app->path = path;
	app->code0_at = res.data_offset;
	app->code0_len = res.data_length;   /* sentinel if unknown */
	app->jump_table_at = jump_table_at;
	app->a5_world_size = 0;   /* default: no SIZE resource yet */
	app->stack_size = 0;
	app->is_24bit = 1;        /* initial profile: 68000, 24-bit addressing */

	free(buf);
	return 0;
}

void classic_free_app(struct classic_app *app) {
	if (!app) return;
	app->path = NULL;
	app->code0_at = 0;
	app->code0_len = 0;
	app->jump_table_at = 0;
	app->a5_world_size = 0;
	app->stack_size = 0;
	app->is_24bit = 0;
}

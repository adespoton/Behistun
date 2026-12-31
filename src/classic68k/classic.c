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
#include "classic_pef.h"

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

	/* Check for cfrg: a PEF/CFM container means this may be a CFM application. */
	int has_cfrg = classic_resource_fork_has_cfrg(buf, len, err);
	if (has_cfrg < 0) { free(buf); return CLASSIC_ERR_FAILURE; }
	if (has_cfrg) {
		/* CFM application: check if it also has CODE 0 (fat binary).
		   If not, treat as pure CFM and load the PEF container from
		   the data fork (the file itself). */
		struct classic_resource res;
		int found_code0 = classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, 0, &res, err) == 0;

		if (!found_code0) {
			/* Pure CFM app: read the data fork (the file itself) to
			   get the PEF container. */
			int dfd = open(path, O_RDONLY);
			if (dfd < 0) { free(buf); return CLASSIC_ERR_FAILURE; }
			off_t dsize = lseek(dfd, 0, SEEK_END);
			if (dsize < 0) { close(dfd); free(buf); return CLASSIC_ERR_FAILURE; }
			uint8_t *dbuf = NULL;
			size_t dlen = 0;
			if (dsize > 0 && dsize < (1u << 24)) {
				dlen = (size_t)dsize;
				dbuf = malloc(dlen);
				if (dbuf) {
					lseek(dfd, 0, SEEK_SET);
					ssize_t drd = read(dfd, dbuf, dlen);
					if (drd < 0 || (size_t)drd != dlen) { free(dbuf); dbuf = NULL; dlen = 0; }
				}
			}
			close(dfd);

			if (!dbuf || dlen == 0) {
				free(buf);
				return CLASSIC_NOT_CLASSIC;   /* can't read data fork */
			}

			/* Parse cfrg to find the PEF offset within the data fork. */
			struct classic_cfrg cfrg;
			if (classic_cfrg_parse(buf, len, &cfrg) != 0) {
				free(buf); free(dbuf);
				return CLASSIC_NOT_CLASSIC;   /* malformed cfrg */
			}

			if (cfrg.data_offset >= dlen) {
				free(buf); free(dbuf);
				return CLASSIC_NOT_CLASSIC;   /* PEF offset out of range */
			}

			/* Transfer ownership of both buffers to *app. */
			app->path = path;
			app->is_cfm = 1;
			app->pef_buf = dbuf;
			app->pef_len = dlen;
			app->pef_at = cfrg.data_offset;   /* hint: relocated at load time */
			app->is_24bit = 0;                /* CFM/PEF uses 32-bit addressing */
			app->fork_buf = buf;              /* keep resource fork for Resource Manager */
			app->fork_at = 0x100u;            /* traditional resource map start */
			app->fork_len = len;

			/* buf owned by app->fork_buf; dbuf owned by app->pef_buf. */
			return CLASSIC_IS_CFM;
		}

		/* CFM app with CODE 0: fall through to CODE path below. */
	}

	/* Find CODE 0. */
	struct classic_resource res;
	if (classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, 0, &res, err) != 0) {
		free(buf);
		return CLASSIC_NOT_CLASSIC;   /* no CODE 0: not a classic CODE app */
	}

	/* res.data_offset is already absolute within the resource fork: it points
	   at the 4-byte big-endian CODE 0 resource length word.  The 16-byte CODE 0
	   header that follows has: above_a5, below_a5, jump_table_size,
	   jump_table_offset (Inside Macintosh: Memory 1992, 7-31). */
	uint32_t code0_len = 0;
	uint32_t jump_table_size = 0;
	if (res.data_offset + 4 <= len) {
		code0_len = ((uint32_t)buf[res.data_offset] << 24) |
		            ((uint32_t)buf[res.data_offset + 1] << 16) |
		            ((uint32_t)buf[res.data_offset + 2] << 8) |
		            (uint32_t)buf[res.data_offset + 3];
	}
	if (res.data_offset + 4 + 12 <= len) {
		/* CODE 0 header: +0x08 = jump table size (jt_size), +0x0C = jump table
		   offset (jt_offset).  We need jt_size for the jump table length
		   used in classic_prepare_memory. */
		jump_table_size = ((uint32_t)buf[res.data_offset + 8] << 24) |
		                  ((uint32_t)buf[res.data_offset + 9] << 16) |
		                  ((uint32_t)buf[res.data_offset + 10] << 8) |
		                  (uint32_t)buf[res.data_offset + 11];
	}

	app->path = path;
	app->code0_at = 0x00200000u;   /* guest address where CODE 0 is loaded */
	/* The internal CODE 0 length word may overstate the actual data size.
	   Clamp to the resource data length from the map entry (not the fork
	   length), so we never copy past the resource's real data. */
	app->code0_len = (code0_len > 0 && code0_len <= res.data_length)
	                 ? code0_len : res.data_length;   /* sentinel if unknown */
	app->jump_table_at = (uint16_t)jump_table_size;
	/* Count CODE segments for jump table size. */
	app->num_segments = classic_resource_fork_count_type(buf, len, CLASSIC_RES_CODE, err);
	/* Collect CODE segment data pointers for LoadSeg.  Each resource's data
	   is preceded by a 4-byte big-endian length word; skip it so seg_bytes[i]
	   points to the actual CODE segment bytes (jump table offset + code). */
	for (uint16_t i = 0; i < app->num_segments && i < 32; i++) {
		struct classic_resource res_i;
		if (classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, i, &res_i, err) == 0 &&
		    res_i.data_offset + 4 <= len) {
			uint32_t slen = ((uint32_t)buf[res_i.data_offset] << 24) |
			                ((uint32_t)buf[res_i.data_offset + 1] << 16) |
			                ((uint32_t)buf[res_i.data_offset + 2] << 8) |
			                (uint32_t)buf[res_i.data_offset + 3];
			app->seg_bytes[i] = buf + res_i.data_offset + 4;
			/* Clamp segment length to the resource data length from the
			   map entry, so we never copy past the resource's real data. */
			app->seg_len[i] = (slen > 0 && slen <= res_i.data_length)
			                  ? slen : res_i.data_length;
		}
	}
	app->a5_world_size = 0;   /* default: no SIZE resource yet */
	app->stack_size = 0;
	app->is_24bit = 1;        /* initial profile: 68000, 24-bit addressing */
	app->fork_buf = buf;
	app->fork_len = (uint32_t)len;
	/* Resource map byte offset within the fork (header +0x04). */
	app->fork_at = (len >= 8) ? (((uint32_t)buf[4] << 24) |
	                             ((uint32_t)buf[5] << 16) |
	                             ((uint32_t)buf[6] << 8) |
	                             (uint32_t)buf[7]) : 0x100u;

	/* Note: buf is NOT freed here.  Ownership transfers to *app via
	   app->fork_buf; the caller must call classic_free_app (which frees
	   fork_buf and pef_buf) when done with the app. */
	return 0;
}

/* Free resources held by *app, including the resource fork buffer
   and PEF container buffer. */
void classic_free_app(struct classic_app *app) {
	if (!app) return;
	free((void *)(uintptr_t)app->fork_buf);
	free((void *)(uintptr_t)app->pef_buf);
	app->path = NULL;
	app->code0_at = 0;
	app->code0_len = 0;
	app->jump_table_at = 0;
	app->a5_world_size = 0;
	app->stack_size = 0;
	app->is_24bit = 0;
	app->fork_buf = NULL;
	app->fork_at = 0;
	app->fork_len = 0;
	app->pef_buf = NULL;
	app->pef_at = 0;
	app->pef_len = 0;
	app->pef_entry = 0;
	app->is_cfm = 0;
}

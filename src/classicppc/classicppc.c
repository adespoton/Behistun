/* classicppc.c - classic PPC application recognition (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Recognises a PowerPC classic Mac application: a file whose resource fork
 * contains a cfrg (Code Fragment Registry) resource pointing to a PEF/CFM
 * container, or a standalone PEF file (starts with "Joy!" magic).
 *
 * Reads the resource fork from disk via macOS's O_FORK mechanism (the
 * standard way to access a file's resource fork on modern macOS without
 * bundling or extracting Apple system files).
 */
#include "classicppc.h"
#include "classic_pef.h"
#include "resource_fork.h"
#include "trap_registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

int classicppc_trace_traps = 0;

static const char *trap_name(uint16_t word) {
	struct classicppc_trap_entry e;
	if (classicppc_trap_lookup(word, &e) == 0) return e.name;
	switch (word) {
	case 0xA9F0: return "LoadSeg";
	case 0xA9F1: return "UnloadSeg";
	case 0xA9F4: return "ExitToShell";
	case 0xA9F5: return "GetAppParms";
	case 0xA9F6: return "InitUtil";
	default: return "?";
	}
}

void classicppc_trace_trap(uint16_t trap_word, const void *regs) {
	if (!classicppc_trace_traps) return;
	fprintf(stderr, "[TRAP] %s pc=$%08x toc=$%08x\n",
		trap_name(trap_word), 0, 0);
	classicppc_trap_stat_record(trap_word, 0);
}

int classicppc_recognise_app(struct classicppc_app *app, const char *path, FILE *err) {
	if (!app || !path) return CLASSICPPC_ERR_FAILURE;
	memset(app, 0, sizeof(*app));

	classicppc_trace_traps = (getenv("CLASSICPPC_TRACE") != NULL
		&& strcmp(getenv("CLASSICPPC_TRACE"), "traps") == 0);

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		fprintf(err, "classicppc: %s: cannot open file\n", path);
		return CLASSICPPC_ERR_FAILURE;
	}

	char rpath[4096];
	int rfd = -1;
	int n = snprintf(rpath, sizeof rpath, "%s/..namedfork/rsrc", path);
	if (n > 0 && (size_t)n < sizeof rpath) {
		rfd = open(rpath, O_RDONLY);
	}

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
	if (rfd >= 0) close(rfd);
	close(fd);

	int has_cfrg = 0;
	if (buf) {
		has_cfrg = classic_resource_fork_has_cfrg(buf, len, err);
		if (has_cfrg < 0) { free(buf); return CLASSICPPC_ERR_FAILURE; }
	}

	if (has_cfrg) {
		int dfd = open(path, O_RDONLY);
		if (dfd < 0) { free(buf); return CLASSICPPC_ERR_FAILURE; }
		off_t dsize = lseek(dfd, 0, SEEK_END);
		if (dsize < 0) { close(dfd); free(buf); return CLASSICPPC_ERR_FAILURE; }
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
			return CLASSICPPC_NOT_CLASSIC;
		}

		struct classic_cfrg cfrg;
		if (classic_cfrg_parse(buf, len, &cfrg) != 0) {
			free(buf); free(dbuf);
			return CLASSICPPC_NOT_CLASSIC;
		}

		if (cfrg.data_offset >= dlen) {
			free(buf); free(dbuf);
			return CLASSICPPC_NOT_CLASSIC;
		}

		app->path = path;
		app->pef_buf = dbuf;
		app->pef_len = dlen;
		app->pef_at = cfrg.data_offset;
		app->pef_entry = cfrg.data_offset;
		app->is_24bit = 0;
		app->fork_buf = buf;
		app->fork_len = len;
		app->fork_at = (len >= 8) ? (((uint32_t)buf[4] << 24) |
		                            ((uint32_t)buf[5] << 16) |
				                    ((uint32_t)buf[6] << 8) |
				                            (uint32_t)buf[7]) : 0x100u;

		return 0;
	}

	int dfd = open(path, O_RDONLY);
	if (dfd >= 0) {
		uint8_t hdr[4];
		ssize_t rd = read(dfd, hdr, 4);
		off_t dsize = lseek(dfd, 0, SEEK_END);
		close(dfd);
		if (rd == 4 && hdr[0] == 0x4A && hdr[1] == 0x6F &&
		    hdr[2] == 0x79 && hdr[3] == 0x21) {
			if (dsize > 0 && dsize < (1u << 24)) {
				uint8_t *dbuf = malloc(dsize);
				if (dbuf) {
					int dfd2 = open(path, O_RDONLY);
					if (dfd2 >= 0) {
						lseek(dfd2, 0, SEEK_SET);
						ssize_t drd = read(dfd2, dbuf, dsize);
						close(dfd2);
						if (drd > 0 && (size_t)drd == dsize) {
							app->path = path;
							app->pef_buf = dbuf;
							app->pef_len = dsize;
							app->pef_at = 0x00200000u;
							app->pef_entry = 0x00200000u;
							app->is_24bit = 0;
							app->fork_buf = NULL;
							app->fork_len = 0;
							app->fork_at = 0;
							free(buf);
							return 0;
						}
						free(dbuf);
					}
				}
			}
		}
	}

	if (buf) {
		struct classic_resource res;
		if (classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, 0, &res, err) == 0) {
			uint32_t code0_len = 0;
			if (res.data_offset + 4 <= len) {
				code0_len = ((uint32_t)buf[res.data_offset] << 24) |
				            ((uint32_t)buf[res.data_offset + 1] << 16) |
				            ((uint32_t)buf[res.data_offset + 2] << 8) |
				            ((uint32_t)buf[res.data_offset + 3]);
				}

				app->path = path;
				app->pef_at = 0x00200000u;
				app->code0_len = code0_len;
				app->is_24bit = 1;
				app->pef_buf = buf;
				app->pef_len = len;
				app->fork_buf = buf;
				app->fork_len = (uint32_t)len;
				app->fork_at = ((len >= 8) ? (((uint32_t)buf[4] << 24) |
				                             ((uint32_t)buf[5] << 16) |
				                             ((uint32_t)buf[6] << 8) |
				                             (uint32_t)buf[7]) : 0x100u);

				return 0;
			}
	}

	free(buf);
	return CLASSICPPC_NOT_CLASSIC;
}

void classicppc_free_app(struct classicppc_app *app) {
	if (!app) return;
	free((void *)(uintptr_t)app->pef_buf);
	app->path = NULL;
	app->pef_at = 0;
	app->pef_len = 0;
	app->pef_entry = 0;
	app->pef_buf = NULL;
	app->fork_buf = NULL;
	app->fork_len = 0;
	app->fork_at = 0;
}

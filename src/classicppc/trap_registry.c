/* trap_registry.c - trap registry loading and statistics for classicppc.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Loads traps.tsv (tab-separated: word/name/status/note) at startup and
 * provides lookup, statistics, and tracing support.
 */
#include "trap_registry.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Maximum number of trap entries. */
#define CLASSICPPC_MAX_TRAPS 4096

static struct classicppc_trap_entry g_traps[CLASSICPPC_MAX_TRAPS];
static size_t g_n_traps = 0;

/* Trap statistics. */
static struct classicppc_trap_stat g_stats[CLASSICPPC_MAX_TRAPS];
static size_t g_n_stats = 0;

static int trap_status_from_str(const char *s) {
	if (strcmp(s, "CLASSIC") == 0) return CLASSICPPC_TRAP_CLASSIC;
	if (strcmp(s, "DARLING") == 0) return CLASSICPPC_TRAP_DARLING;
	if (strcmp(s, "TODO") == 0) return CLASSICPPC_TRAP_TODO;
	if (strcmp(s, "ABSENT") == 0) return CLASSICPPC_TRAP_ABSENT;
	if (strcmp(s, "UNSUPPORTED") == 0) return CLASSICPPC_TRAP_UNSUPPORTED;
	return CLASSICPPC_TRAP_UNSUPPORTED;
}

int classicppc_trap_load(const char *path) {
	FILE *f = fopen(path, "r");
	if (!f) {
		fprintf(stderr, "classicppc: cannot open traps.tsv: %s\n", path);
		return -1;
	}

	char line[1024];
	while (fgets(line, sizeof line, f)) {
		/* Skip blank lines and comments. */
		if (line[0] == '\n' || line[0] == '#' || line[0] == '\r')
			continue;

		/* Parse: word\tname\tstatus\tnote */
		char word_str[16], name[128], status[32], note[256];
		if (sscanf(line, "%15[^\t]\t%127[^\t]\t%31[^\t]\t%255[^\n]",
			   word_str, name, status, note) < 3)
			continue;

		uint16_t word = (uint16_t)strtoul(word_str, NULL, 16);
		if (g_n_traps >= CLASSICPPC_MAX_TRAPS) break;

		struct classicppc_trap_entry *e = &g_traps[g_n_traps++];
		e->word = word;
		e->name = strdup(name);
		e->status = trap_status_from_str(status);
		e->note = strdup(note);
	}

	fclose(f);
	fprintf(stderr, "classicppc: loaded %zu trap entries from %s\n",
		g_n_traps, path);
	return 0;
}

int classicppc_trap_lookup(uint16_t word, struct classicppc_trap_entry *out) {
	for (size_t i = 0; i < g_n_traps; i++) {
		if (g_traps[i].word == word) {
			*out = g_traps[i];
			return 0;
		}
	}
	return -1;
}

size_t classicppc_trap_count(void) {
	return g_n_traps;
}

const struct classicppc_trap_entry *classicppc_trap_at(size_t index) {
	if (index >= g_n_traps) return NULL;
	return &g_traps[index];
}

static struct classicppc_trap_stat *find_stat(uint16_t word) {
	for (size_t i = 0; i < g_n_stats; i++)
		if (g_stats[i].word == word)
			return &g_stats[i];
	if (g_n_stats >= CLASSICPPC_MAX_TRAPS) return NULL;
	struct classicppc_trap_stat *s = &g_stats[g_n_stats++];
	memset(s, 0, sizeof *s);
	s->word = word;
	return s;
}

void classicppc_trap_stat_record(uint16_t word, uint32_t pc) {
	struct classicppc_trap_stat *s = find_stat(word);
	if (!s) return;
	s->call_count++;
	if (s->call_count == 1)
		s->first_pc = pc;
}

size_t classicppc_trap_stat_count(void) {
	return g_n_stats;
}

int classicppc_trap_stat_at(size_t i, struct classicppc_trap_stat *out) {
	if (i >= g_n_stats) return -1;
	*out = g_stats[i];
	return 0;
}

int classicppc_trace_unknown_lowmem(uint32_t a) {
	(void)a;
	return 1;
}

void classicppc_trace_dump(FILE *out) {
	fprintf(out, "classicppc: trap call statistics:\n");
	for (size_t i = 0; i < g_n_stats; i++) {
		fprintf(out, "classicppc:   trap 0x%04x %-20s calls=%u first_pc=$%08x\n",
			g_stats[i].word, g_stats[i].name,
			g_stats[i].call_count, g_stats[i].first_pc);
	}
}

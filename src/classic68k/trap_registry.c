/* trap_registry.c - machine-readable trap classification registry (Phase 5).
 *
 * Behistun-owned code. Modeled on Darling's trap-status.tsv (a design
 * reference; not copied).  Loads traps.tsv and provides lookup by trap word.
 *
 * Phase 5 additions: trap call statistics for tracing mode.
 */
#include "trap_registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *classic68k_traps_tsv_path(void) {
    static char path[2048];
    static int initialized = 0;
    if (!initialized) {
        const char *file = __FILE__;
        const char *last_slash = strrchr(file, '/');
        if (last_slash) {
            size_t dir_len = last_slash - file;
            if (dir_len > 0 && dir_len < sizeof(path) - 20) {
                memcpy(path, file, dir_len);
                path[dir_len] = '/';
                memcpy(path + dir_len + 1, "traps.tsv", 10);
                path[dir_len + 11] = '\0';
            } else {
                memcpy(path, "src/classic68k/traps.tsv", 23);
                path[23] = '\0';
            }
        } else {
            memcpy(path, "src/classic68k/traps.tsv", 23);
            path[23] = '\0';
        }
        initialized = 1;
    }
    return path;
}

static struct classic68k_trap_entry *g_entries = NULL;
static size_t g_nentries = 0;
static int g_loaded = 0;

/* Trap call statistics: one entry per trap word that has been called. */
struct classic68k_stat_entry {
	uint16_t word;
	const char *name;
	uint32_t call_count;
	uint32_t first_pc;
};
static struct classic68k_stat_entry *g_stats = NULL;
static size_t g_nstats = 0;
static size_t g_stats_cap = 0;

/* Unknown low-memory read tracking: bitmap of addresses that have been read
   at least once while tracing. 64 KiB of addresses => 8 KiB bitmap. */
static uint8_t g_lowmem_seen[0x10000 / 8];
static int g_lowmem_seen_init = 0;

static enum classic68k_trap_status parse_status(const char *s) {
	if (!strcmp(s, "CLASSIC")) return CLASSIC68K_TRAP_CLASSIC;
	if (!strcmp(s, "DARLING")) return CLASSIC68K_TRAP_DARLING;
	if (!strcmp(s, "TODO")) return CLASSIC68K_TRAP_TODO;
	if (!strcmp(s, "ABSENT")) return CLASSIC68K_TRAP_ABSENT;
	if (!strcmp(s, "UNSUPPORTED")) return CLASSIC68K_TRAP_UNSUPPORTED;
	return CLASSIC68K_TRAP_TODO;
}

static void load_registry(void) {
	if (g_loaded) return;
	FILE *f = fopen(classic68k_traps_tsv_path(), "r");
	if (!f) {
		/* Fall back to a minimal built-in registry so the subsystem still works
		   without the TSV file at runtime. */
		static const struct classic68k_trap_entry builtin[] = {
			{ 0xA9F4, "ExitToShell", CLASSIC68K_TRAP_CLASSIC, "clean application exit" },
			{ 0xA89F, "_Unimplemented", CLASSIC68K_TRAP_ABSENT, "default unimplemented trap" },
		};
		g_entries = (struct classic68k_trap_entry *)builtin;
		g_nentries = sizeof(builtin) / sizeof(builtin[0]);
		g_loaded = 1;
		return;
	}

	char line[256];
	size_t cap = 0;
	while (fgets(line, sizeof line, f)) {
		/* Skip comments and blank lines. */
		if (line[0] == '#' || line[0] == '\n' || line[0] == '\r' || line[0] == 0) continue;

		uint32_t word;
		char name[64], status[32], note[256];
		if (sscanf(line, "%x %63s %31s %255[^\n]", &word, name, status, note) < 3) continue;

		if (g_nentries >= cap) {
			cap = cap ? cap * 2 : 32;
			g_entries = realloc(g_entries, cap * sizeof *g_entries);
		}
		struct classic68k_trap_entry *e = &g_entries[g_nentries++];
		e->word = (uint16_t)word;
		e->name = strdup(name);
		e->status = parse_status(status);
		e->note = strdup(note);
	}
	fclose(f);
	g_loaded = 1;
}

int classic68k_trap_lookup(uint16_t word, struct classic68k_trap_entry *out) {
	load_registry();
	for (size_t i = 0; i < g_nentries; i++) {
		if (g_entries[i].word == word) {
			if (out) *out = g_entries[i];
			return 0;
		}
	}
	return -1;   /* not present: treated as TODO */
}

size_t classic68k_trap_count(void) {
	load_registry();
	return g_nentries;
}

const struct classic68k_trap_entry *classic68k_trap_at(size_t index) {
	load_registry();
	if (index >= g_nentries) return NULL;
	return &g_entries[index];
}

/* Trap call statistics recording (Phase 5 tracing). */
void classic68k_trap_stat_record(uint16_t word, uint32_t pc) {
	/* Find the entry in the registry to get its name. */
	const char *name = "?";
	for (size_t i = 0; i < g_nentries; i++) {
		if (g_entries[i].word == word) {
			name = g_entries[i].name;
			break;
		}
	}

	/* Find or create a stats entry for this word. */
	for (size_t i = 0; i < g_nstats; i++) {
		if (g_stats[i].word == word) {
			g_stats[i].call_count++;
			return;
		}
	}

	/* New entry: grow the stats array. */
	if (g_nstats >= g_stats_cap) {
		size_t new_cap = g_stats_cap ? g_stats_cap * 2 : 16;
		struct classic68k_stat_entry *new_stats =
			realloc(g_stats, new_cap * sizeof *new_stats);
		if (!new_stats) return;   /* out of memory: skip tracking */
		g_stats = new_stats;
		g_stats_cap = new_cap;
	}
	g_stats[g_nstats].word = word;
	g_stats[g_nstats].name = name;
	g_stats[g_nstats].call_count = 1;
	g_stats[g_nstats].first_pc = pc;
	g_nstats++;
}

size_t classic68k_trap_stat_count(void) {
	return g_nstats;
}

int classic68k_trap_stat_at(size_t i, struct classic68k_trap_stat *out) {
	if (!out || i >= g_nstats) return -1;
	out->word = g_stats[i].word;
	out->name = g_stats[i].name;
	out->call_count = g_stats[i].call_count;
	out->first_pc = g_stats[i].first_pc;
	return 0;
}

/* Unknown low-memory read tracking (Phase 5 tracing). */
void classic68k_trace_unknown_lowmem_init(void) {
	if (!g_lowmem_seen_init) {
		memset(g_lowmem_seen, 0, sizeof g_lowmem_seen);
		g_lowmem_seen_init = 1;
	}
}

/* Returns 1 if address `a` was not previously seen as a low-memory read,
   0 otherwise. Marks it as seen on first call. */
int classic68k_trace_unknown_lowmem(uint32_t a) {
	if (a >= 0x10000u) return 0;   /* only track below 64 KiB */
	classic68k_trace_unknown_lowmem_init();
	size_t byte = a >> 3;
	unsigned bit = a & 7u;
	if (g_lowmem_seen[byte] & (1u << bit)) return 0;
	g_lowmem_seen[byte] |= (uint8_t)(1u << bit);
	return 1;
}

/* Dump trap statistics and unknown low-memory reads (Phase 5 tracing). */
void classic68k_trace_dump(FILE *out) {
	if (!out) out = stderr;
	fprintf(out, "classic68k: trap call statistics:\n");
	for (size_t i = 0; i < g_nstats; i++) {
		fprintf(out, "classic68k:   trap 0x%04x %-20s calls=%u first_pc=$%08x\n",
			g_stats[i].word, g_stats[i].name,
			g_stats[i].call_count, g_stats[i].first_pc);
	}
	fprintf(out, "classic68k: unknown low-memory reads:\n");
	int any = 0;
	for (uint32_t a = 0; a < 0x10000u; a++) {
		size_t byte = a >> 3;
		unsigned bit = a & 7u;
		if (g_lowmem_seen[byte] & (1u << bit)) {
			fprintf(out, "classic68k:   lowmem $%04x\n", a);
			any = 1;
		}
	}
	if (!any) {
		fprintf(out, "classic68k:   (none)\n");
	}
}

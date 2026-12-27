/* trap_registry.c - machine-readable trap classification registry (Phase 3).
 *
 * Behistun-owned code. Modeled on Darling's trap-status.tsv (a design
 * reference; not copied).  Loads traps.tsv and provides lookup by trap word.
 */
#include "trap_registry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *classic68k_traps_tsv_path = "src/classic68k/traps.tsv";

static struct classic68k_trap_entry *g_entries = NULL;
static size_t g_nentries = 0;
static int g_loaded = 0;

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
	FILE *f = fopen(classic68k_traps_tsv_path, "r");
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

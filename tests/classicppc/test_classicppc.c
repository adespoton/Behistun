/* test_classicppc.c - Phase 1 proof of concept for classic PPC runtime.
 *
 * Loads a classic PPC application (PEF/CFM binary) and launches it,
 * running until ExitToShell or fault.
 *
 * Usage: test_classicppc <app-path>
 *
 * All code is Behistun-owned; no Apple binaries are included.
 */

#include "classicppc.h"
#include "classicppc_run.h"
#include "resource_fork.h"

#include "ppcx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* g_exe_path stub for ppx lib. */
char g_exe_path[1024] = { 0 };

/* sr.o stubs. */
void *srh_file = 0;
void *srh_live = 0;
void *srh_speak = 0;
void *srh_speaking = 0;
void *srh_status = 0;
void *srh_stop = 0;
void *srh_stop_speech = 0;

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <app-path>\n", argv[0]);
        return 2;
    }
    const char *path = argv[1];

    setvbuf(stderr, NULL, _IONBF, 0);

    mem_init();

    struct classicppc_app app;
    memset(&app, 0, sizeof(app));

    int rc = classicppc_recognise_app(&app, path, stderr);
    if (rc == CLASSICPPC_NOT_CLASSIC) {
        fprintf(stderr, "%s: not a classic PPC application\n", path);
        return 1;
    }
    if (rc == CLASSICPPC_ERR_FAILURE) {
        fprintf(stderr, "%s: recognition failure\n", path);
        return 1;
    }
    fprintf(stderr, "Recognised %s: PPC (pef_at=0x%08x pef_len=%u)\n",
        path, app.pef_at, app.pef_len);

    struct classicppc_launch l;
    memset(&l, 0, sizeof(l));

    if (classicppc_launch_prepare(&l, &app, NULL, stderr) != 0) {
        fprintf(stderr, "%s: launch prepare failed\n", path);
        classicppc_free_app(&app);
        return 1;
    }

    fprintf(stderr, "%s: launching run loop...\n", path);
    fflush(stderr);
    int runrc = classicppc_run(&l, stderr);
    fprintf(stderr, "%s: run returned %d\n", path, runrc);

    classicppc_launch_free(&l);
    classicppc_free_app(&app);
    return runrc == 0 ? 0 : 1;
}

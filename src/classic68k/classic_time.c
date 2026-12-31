/* classic_time.c - Time Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Time Manager traps using host monotonic time.  Tasks are
 * tracked in a fixed-size table keyed by guest TMTask address.
 *
 * Delay sleeps the caller for the requested number of ticks
 * (60ths of a second).  InsTime/RmvTime add/remove tasks from the
 * table.  PrimeTime schedules a task with a due time.
 *
 * Actual task execution (calling tmAddr when due) is not implemented;
 * tasks are tracked but not invoked.  This is sufficient for apps that
 * use Delay for timing and install/remove tasks without relying on
 * them firing.
 */

#include "classic_time.h"

#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, mem_mapped */
#include "lowmem.h" /* LM_MemErr */

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Task table. */
static struct classic_time_task g_tasks[CLASSIC_TIME_MAX_TASKS];
static int g_time_inited = 0;

static double monotonic_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void time_ensure_inited(void) {
    if (g_time_inited) return;
    memset(g_tasks, 0, sizeof(g_tasks));
    g_time_inited = 1;
}

static int find_task_slot(uint32_t task_ptr) {
    for (int i = 0; i < CLASSIC_TIME_MAX_TASKS; i++) {
        if (g_tasks[i].in_use && g_tasks[i].q_link == task_ptr)
            return i;
        /* Also match by tm_addr stored as the task pointer */
        if (g_tasks[i].in_use && g_tasks[i].tm_addr == task_ptr)
            return i;
    }
    return -1;
}

static int free_task_slot(void) {
    for (int i = 0; i < CLASSIC_TIME_MAX_TASKS; i++) {
        if (!g_tasks[i].in_use) return i;
    }
    return -1;
}

void classic_time_init(void) {
    time_ensure_inited();
}

void classic_time_shutdown(void) {
    memset(g_tasks, 0, sizeof(g_tasks));
    g_time_inited = 0;
}

int classic_time_delay(uint32_t ticks) {
    /* Sleep for ticks / 60 seconds.  Use nanosleep for accuracy. */
    if (ticks == 0) return 0;
    double seconds = (double)ticks / 60.0;
    struct timespec req, rem;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = (long)((seconds - req.tv_sec) * 1e9);
    while (nanosleep(&req, &rem) == -1) {
        req = rem;
    }
    return 0;   /* noErr */
}

int classic_time_ins_time(uint32_t task_ptr) {
    time_ensure_inited();
    if (find_task_slot(task_ptr) >= 0) return 0;   /* already installed */

    int slot = free_task_slot();
    if (slot < 0) return -1;   /* table full */

    /* Read TMTask fields from guest memory. */
    if (!mem_mapped(task_ptr, 12)) return -1;
    g_tasks[slot].in_use = 1;
    g_tasks[slot].q_link = task_ptr;   /* use guest ptr as identity */
    g_tasks[slot].q_type = ld16(task_ptr + 4);
    g_tasks[slot].tm_addr = ld32(task_ptr + 6);
    g_tasks[slot].tm_count = (int32_t)ld32(task_ptr + 10);
    g_tasks[slot].tm_wake_up = 0;
    g_tasks[slot].tm_reserved = 0;
    g_tasks[slot].due_time = 0.0;

    return 0;   /* noErr */
}

int classic_time_rmv_time(uint32_t task_ptr) {
    time_ensure_inited();
    int slot = find_task_slot(task_ptr);
    if (slot < 0) return -1;   /* not installed */

    g_tasks[slot].in_use = 0;
    g_tasks[slot].q_link = 0;
    g_tasks[slot].q_type = 0;
    g_tasks[slot].tm_addr = 0;
    g_tasks[slot].tm_count = 0;
    g_tasks[slot].tm_wake_up = 0;
    g_tasks[slot].tm_reserved = 0;
    g_tasks[slot].due_time = 0.0;

    return 0;   /* noErr */
}

int classic_time_prime_time(uint32_t task_ptr, int32_t delay) {
    time_ensure_inited();
    int slot = find_task_slot(task_ptr);
    if (slot < 0) return -1;   /* not installed */

    g_tasks[slot].tm_count = delay;
    /* Compute due time from host monotonic clock.
       delay > 0: milliseconds.  delay < 0: negated microseconds. */
    double now = monotonic_seconds();
    if (delay >= 0) {
        g_tasks[slot].due_time = now + (double)delay / 1000.0;
    } else {
        g_tasks[slot].due_time = now - (double)delay / 1000000.0;
    }

    return 0;   /* noErr */
}

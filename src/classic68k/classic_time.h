#ifndef CLASSIC68K_CLASSIC_TIME_H
#define CLASSIC68K_CLASSIC_TIME_H

#include <stdint.h>

/* classic_time.h - Time Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Time Manager traps: Delay, InsTime, RmvTime, PrimeTime.
 * Tasks are tracked in a fixed-size table.  Delay sleeps the caller
 * for the requested number of ticks (60ths of a second).
 *
 * TMTask record layout (guest memory):
 *   qLink (4)   - next task pointer
 *   qType (2)   - queue type
 *   tmAddr (4)  - task routine address
 *   tmCount (4) - delay count
 *   tmWakeUp (4)- extended task wake-up time (InsXTime)
 *   tmReserved (4) - reserved
 */

#define CLASSIC_TIME_MAX_TASKS 16

/* Time Manager trap words. */
#define TRAP_DELAY     0xA03Bu   /* Delay: D0 = duration in ticks */
#define TRAP_INS_TIME  0xA058u   /* InsTime: A0 = TMTask ptr */
#define TRAP_RMV_TIME  0xA059u   /* RmvTime: A0 = TMTask ptr */
#define TRAP_PRIME_TIME 0xA05Au  /* PrimeTime: A0 = TMTask ptr, D0 = delay */

/* Time task record. */
struct classic_time_task {
    int     in_use;        /* 1 if this slot is active */
    uint32_t q_link;       /* next task (guest address) */
    uint16_t q_type;       /* queue type */
    uint32_t tm_addr;      /* task routine address */
    int32_t  tm_count;     /* delay count (ms if positive, us negated if negative) */
    uint32_t tm_wake_up;   /* extended task wake-up */
    uint32_t tm_reserved;  /* reserved */
    double   due_time;     /* when the task is due (host monotonic seconds) */
};

/* Initialize the Time Manager. */
void classic_time_init(void);

/* Shut down the Time Manager. */
void classic_time_shutdown(void);

/* Delay: sleep for `ticks` (1/60 second each).  Returns noErr. */
int classic_time_delay(uint32_t ticks);

/* InsTime: install a task.  `task_ptr` is guest address of TMTask. */
int classic_time_ins_time(uint32_t task_ptr);

/* RmvTime: remove a task.  `task_ptr` is guest address of TMTask. */
int classic_time_rmv_time(uint32_t task_ptr);

/* PrimeTime: set a task to run after `delay`.  `task_ptr` is guest address. */
int classic_time_prime_time(uint32_t task_ptr, int32_t delay);

#endif /* CLASSIC68K_CLASSIC_TIME_H */

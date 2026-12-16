/* Waiting for a turn at the guest lock (patches/guest-lock.patch). */
#ifndef NX_GIL_H
#define NX_GIL_H

#include <stdint.h>

/* A cache line each: waiters of different tickets do not share one. */
typedef struct {
    int32_t turn, asleep;
} __attribute__((aligned(64))) nx_gil_slot;

/* Sleeps unless the slot's turn is no longer `turn`; 0 when `ns` ran out. */
int nx_gil_sleep(nx_gil_slot *slot, int32_t turn, int64_t ns);
void nx_gil_signal(nx_gil_slot *slot);

/* Waits awake, for at most `us`, until *value is `want`; 1 if it is. */
int nx_gil_spin(const volatile uint64_t *value, uint64_t want, int us);

/* This thread runs the game's code: it goes one step above the renderer's
 * threads. The guest lock is handed to the next in line even while it sleeps,
 * and the game stands still until it gets a core. */
void nx_gil_guest_thread(const char *label);

#endif

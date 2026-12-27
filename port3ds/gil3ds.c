// The guest lock (fair ticket lock) on libctru events. The pthread condition variable version lost
// wakeups: a ticket was served while its owner stayed asleep. A LightEvent remembers the signal.
#include <3ds.h>
#include "../runtime/rt.h"

#define SLOTS 32   // more than the number of guest threads
uint32_t gil_next, gil_serving;
volatile int gil_contended;
static int waiters;
static LightEvent ev[SLOTS];
static uint64_t t0;

__attribute__((constructor)) static void init(void) { for (int i = 0; i < SLOTS; i++) LightEvent_Init(&ev[i], RESET_ONESHOT); }

#ifdef PROF   // what a thread was in, for when it is back
extern volatile uint32_t prof_cur; static __thread uint32_t prof_was;
#endif
// What the game's own thread waits for: who gave the lock up, for how long, and how long it then stood in the queue
static __thread int mine; static struct { void *who; uint32_t n; uint64_t away, line; } wt[32]; static void *who; static uint64_t t_gone;
void gil_mine(void) { mine = 1; }
uint32_t gil_lost[3]; static uint32_t most_; int g_pacing;      // for the black box, in us
static void waited(uint64_t t1, uint64_t t2) {
    if (!gil_lost[2]) most_ = 0;
    int i = 0; while (i < 31 && wt[i].who && wt[i].who != who) i++;
    wt[i].who = who; wt[i].n++; wt[i].away += t1 - t_gone; wt[i].line += t2 - t1;
    if (g_pacing) return; uint32_t a = (uint32_t)((t1 - t_gone) / 268), b = (uint32_t)((t2 - t1) / 268); gil_lost[0] += a; gil_lost[1] += b; if (a + b > most_) { most_ = a + b; gil_lost[2] = (uint32_t)who; }
}
void gil_report(uint32_t f) {
    if (!f) return;
    for (int i = 0; i < 32; i++) if (wt[i].away + wt[i].line > 268111ull * 25) fprintf(stderr, "[wait] %p: %lu times, away %lu ms, in the queue %lu ms\n", wt[i].who, (unsigned long)wt[i].n, (unsigned long)(wt[i].away / 268111), (unsigned long)(wt[i].line / 268111));
    memset(wt, 0, sizeof wt);
}
void gil_lock(void) {
    uint64_t t_ask = mine ? svcGetSystemTick() : 0;
    uint32_t t = __atomic_fetch_add(&gil_next, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&gil_serving, __ATOMIC_SEQ_CST) != t) {
        __atomic_add_fetch(&waiters, 1, __ATOMIC_SEQ_CST);
        gil_contended = 1;
        while (__atomic_load_n(&gil_serving, __ATOMIC_SEQ_CST) != t) LightEvent_Wait(&ev[t % SLOTS]);
        __atomic_sub_fetch(&waiters, 1, __ATOMIC_SEQ_CST);
    }
    gil_contended = __atomic_load_n(&waiters, __ATOMIC_SEQ_CST) > 0;
    t0 = svcGetSystemTick(); if (mine && who) waited(t_ask, t0);
#ifdef PROF
    prof_cur = prof_was;
#endif
}
void gil_unlock(void) {
    if (mine) { who = __builtin_return_address(0); t_gone = svcGetSystemTick(); }
#ifdef PROF
    prof_was = prof_cur; prof_cur = GA(0) + 3;
#endif
    uint32_t n = __atomic_add_fetch(&gil_serving, 1, __ATOMIC_SEQ_CST);
    LightEvent_Signal(&ev[n % SLOTS]);
}
// Threads of equal priority are not time-sliced and the game busy-waits for its input threads. A ticker
// (plat3ds.c) raises gil_contended; the sleep lets any ready thread run.
void gil_yield(void) {
    if (!gil_contended || svcGetSystemTick() - t0 < 268112ull * 2) return;   // 2 ms slice
    gil_unlock();
    svcSleepThread(20000);
    gil_lock();
}

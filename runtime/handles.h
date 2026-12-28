#pragma once
#include "rt.h"
#include <pthread.h>

typedef struct NThread {
    CPU cpu;
    uint32_t tls[64];
    uint32_t last_error;
    uint32_t tid;
    uint32_t tib;
    uint32_t stack_lo, stack_hi;
    uint32_t handle;
} NThread;

enum { H_NONE, H_FILE, H_EVENT, H_SEM, H_MUTEX, H_THREAD, H_FIND, H_MAPPING, H_HEAP, H_MODULE, H_MISC };

typedef struct Handle {
    int type;
    int fd;                 // H_FILE
    char *path;
    int signaled, manual;   // H_EVENT
    int count, max;         // H_SEM
    uint32_t owner;         // H_MUTEX
    int done; uint32_t exit_code; pthread_t th; int suspended; // H_THREAD
    void *find;             // H_FIND
    uint32_t file;          // H_MAPPING: file handle
    uint8_t *mem; uint32_t len, pos;   // H_FILE that is wholly in memory (port3ds/pack3ds.c); fd is -1
    int wr;                            // H_FILE that is written into mem, and to the card when it is closed (port3ds/save3ds.c)
    int ro, parked; int64_t at; uint32_t used;   // H_FILE only read: may be closed at the system meanwhile (fileio.c, live)
} Handle;

#define MAXH 4096
#ifdef __3DS__
int save_is(const char *p), save_later(const char *p, uint8_t *b, uint32_t n), save_name(int i, char *o); uint8_t *save_get(const char *p, uint32_t *n); void save_wait(void), save_wait_for(const char *p); int save_size(const char *p, uint32_t *n);
#define KEEP 3               // files the game only reads that stay open at the system
void park(int keep), live(Handle *x);
#else
#define park(n) ((void)0)
#define KEEP 0
#define live(x) ((void)0)
#endif
uint32_t handle_new(int type);
Handle *handle_get(uint32_t h);
void handle_close(uint32_t h);
void handles_signal(void);    // wakes threads waiting on objects

NThread *nthread(CPU *R);
uint32_t thread_setup_tib(NThread *t);
void set_last_error(CPU *R, uint32_t e);

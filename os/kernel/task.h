#ifndef TASK_H
#define TASK_H
#include "types.h"

#define MAX_TASKS   8
#define STACK_BYTES 4096

typedef struct { int count; } Semaphore;

/* Everything trap.S saves. regs[0] is the pc, since x0 needs no saving. */
typedef struct { u32 regs[32]; u32 mstatus; } Frame;

typedef enum { TASK_FREE, TASK_READY, TASK_SLEEPING, TASK_WAITING } TaskState;

/* web/wasm.c reads this table from outside and has to know its layout. */
typedef struct {
    Frame       frame;      /* must stay first: mscratch points here */
    TaskState   state;
    const char *name;
    u32         ticks;      /* timer ticks that hit this task */
    u32         wake_at;    /* TASK_SLEEPING: tick to wake up at */
    Semaphore  *waits_for;  /* TASK_WAITING */
    Semaphore  *on_exit;    /* posted when the task ends, however it ends */
    u32        *stack;
} Task;

extern Task  tasks[MAX_TASKS];
extern Task *current;

int  task_create(const char *name, void (*entry)(void), Semaphore *on_exit);
int  task_kill(int id);
void task_yield(void);
void task_sleep_ms(u32 ms);
void sched_start(void) __attribute__((noreturn));

void sem_wait(Semaphore *s);
void sem_post(Semaphore *s);
#endif

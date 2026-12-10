/* The game's threads in the port. On the PS1 a thread runs on the stack in
 * its slot of g_threads, some 900 bytes, and thread_yield goes from one to
 * the next by its saved registers. Here each runs on a host stack of its own,
 * outside the PS1's memory, as the system's own kind of thread that another
 * one switches to: a fiber on Windows, a context elsewhere. All of them run
 * in the program's one thread of the system, one at a time: PSY-Z's kernel
 * lock and the window's graphics belong to that one.
 *
 * A slot's saved stack pointer names its thread here, so that a copy of a
 * slot, which REQUIRE puts back later, keeps its thread. A thread that no
 * word of the PS1's RAM names is over, and its stack is used again.
 */
#ifndef _WIN32
#    define _GNU_SOURCE
#endif
#include "threads.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <sys/mman.h>
#    include <ucontext.h>
#endif

#include "fft/port.h"
#include "memory.h"

enum {
    STACK_BYTES = 0x100000,
    GUARD_BYTES = 0x1000, /* at the stack's end, where a thread that passes it faults */
    THREADS_KEPT = 32,    /* made before one that is over is looked for */
    THREADS_MAX = 256
};

typedef struct host_thread {
    void (*code)(void);
    int in_use;
#ifdef _WIN32
    void* fiber;
#else
    char* stack;
    ucontext_t context;
#endif
} host_thread_t;

/* The first one is the program's own, whose stack is main's. */
static host_thread_t threads[THREADS_MAX];
static int thread_count;
static host_thread_t* running;
/* What the program's own thread calls when it goes on. */
static void (*main_calls)(void);

static void stop(const char* what) {
    fprintf(stderr, "port: %s\n", what);
    exit(3);
}

static void init(void) {
    if (running != NULL) {
        return;
    }
    running = &threads[0];
    running->in_use = 1;
    thread_count = 1;
#ifdef _WIN32
    running->fiber = ConvertThreadToFiber(NULL);
    if (running->fiber == NULL) {
        stop("the system makes no fiber of the program's thread");
    }
#endif
}

/* On the PS1 a thread starts with its return address at its own code, so
 * code that returns starts again. */
static void run(void) {
    for (;;) {
        running->code();
    }
}

#ifdef _WIN32
/* Windows does not align a fiber's stack as GCC's code expects. */
static void CALLBACK __attribute__((force_align_arg_pointer)) run_fiber(void* nothing) {
    (void)nothing;
    run();
}
#endif

/* Has thread start from its code when it next runs. */
static void prepare(host_thread_t* thread) {
#ifdef _WIN32
    if (thread->fiber != NULL) {
        DeleteFiber(thread->fiber);
    }
    thread->fiber = CreateFiberEx(0, STACK_BYTES, 0, run_fiber, NULL);
    if (thread->fiber == NULL) {
        stop("the system makes no more fibers");
    }
#else
    if (thread->stack == NULL) {
        void* stack = mmap(
            NULL, STACK_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
        if (stack == MAP_FAILED || mprotect(stack, GUARD_BYTES, PROT_NONE) != 0) {
            stop("the system gives no stack for a thread");
        }
        thread->stack = stack;
    }
    getcontext(&thread->context);
    thread->context.uc_stack.ss_sp = thread->stack;
    thread->context.uc_stack.ss_size = STACK_BYTES;
    thread->context.uc_link = NULL;
    makecontext(&thread->context, run, 0);
#endif
}

/* The thread a word of the PS1's RAM names, or NULL. */
static host_thread_t* named(uint32_t word) {
    uint32_t offset = word - (uint32_t)(uintptr_t)threads;
    return offset < sizeof threads && offset % sizeof *threads == 0 ? &threads[offset / sizeof *threads] : NULL;
}

/* Finds the threads that are over. A word that names one by chance only
 * keeps it. */
static void find_unused(void) {
    const uint32_t *word = (const uint32_t*)(uintptr_t)RAM_ADDR, *end = word + RAM_BYTES / sizeof *word;
    int i;
    for (i = 1; i < thread_count; i++) {
        threads[i].in_use = &threads[i] == running;
    }
    for (; word < end; word++) {
        host_thread_t* thread = named(*word);
        if (thread != NULL) {
            thread->in_use = 1;
        }
    }
}

static host_thread_t* unused(void) {
    int i;
    for (i = 1; i < thread_count; i++) {
        if (!threads[i].in_use) {
            return &threads[i];
        }
    }
    return NULL;
}

void* port_thread_current(void) {
    init();
    return running;
}

void* port_thread_new(void (*code)(void)) {
    host_thread_t* thread;
    init();
    thread = unused();
    if (thread == NULL && thread_count >= THREADS_KEPT) {
        find_unused();
        thread = unused();
    }
    if (thread == NULL) {
        if (thread_count == THREADS_MAX) {
            stop("the game has too many threads");
        }
        thread = &threads[thread_count++];
    }
    thread->in_use = 1;
    thread->code = code;
    prepare(thread);
    return thread;
}

void port_thread_switch(void* thread) {
    host_thread_t *to = named((uint32_t)(uintptr_t)thread), *from = running;
    if (to == NULL || to - threads >= thread_count) {
        stop("the game goes on with a thread it never started");
    }
    if (to != from) {
        running = to;
#ifdef _WIN32
        SwitchToFiber(to->fiber);
#else
        swapcontext(&from->context, &to->context);
#endif
    }
    if (running == &threads[0] && main_calls != NULL) {
        void (*function)(void) = main_calls;
        main_calls = NULL;
        function();
    }
}

void port_thread_run_on_main(void (*function)(void)) {
    init();
    main_calls = function;
    port_thread_switch(&threads[0]);
}

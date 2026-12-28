/* The game's threads in the port. On the PS1 a thread runs on the stack in
 * its slot of g_threads, some 900 bytes, and thread_yield goes from one to
 * the next by its saved registers. Here each runs on a host stack of its own,
 * as the system's own kind of thread that another one switches to: a fiber
 * on Windows, a context elsewhere. All of them run in the program's one
 * thread of the system, one at a time: PSY-Z's kernel lock and the window's
 * graphics belong to that one.
 *
 * The game builds primitives and ordering tables on its stacks, and a list
 * holds the PS1's 24-bit addresses, which reach the 16 MiB from 0x80000000.
 * So every stack of the game's code lies in [STACKS_ADDR, STACKS_END), past
 * the RAM and its mirrors, which memory.c reserves: the game's main thread's,
 * which runs the game from its main, and each of the others', each above
 * a page no stack holds, where a thread that passes its stack's end faults.
 * On Windows a fiber starts on the system's stack and moves to its own, whose
 * bounds the thread's information block gets after each switch, as the
 * system's exception handling reads them there; that page is the system's
 * guard page, as below its own stacks, where it raises a stack overflow.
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

#include "bridge.h"
#include "fft/port.h"
#include "memory.h"

enum {
    /* Below the main thread's stack, which no stack holds, so that a frame
     * past its end faults there rather than in the RAM's mirrors. */
    LOW_BYTES = 0x10000,
    MAIN_STACK_BYTES = 0x100000, /* the game's main thread's */
    GUARD_BYTES = 0x1000,        /* the page below each stack */
    STACK_BYTES = 0x30000,       /* each other thread's, after the main one's */
    THREADS_MAX = 1 + (STACKS_END - STACKS_ADDR - LOW_BYTES - MAIN_STACK_BYTES) / (GUARD_BYTES + STACK_BYTES)
};

typedef struct host_thread {
    port_game_function_t code;
    int in_use;
    char* stack; /* its lowest address, above the space no stack holds */
    uint32_t stack_bytes;
#ifdef _WIN32
    void* fiber;
#else
    ucontext_t context;
#endif
} host_thread_t;

/* The first one is the game's main thread. */
static host_thread_t threads[THREADS_MAX];
static int thread_count;
static host_thread_t* running;
/* The program's own thread, on the system's stack, which waits while the
 * game's main thread runs. */
static host_thread_t program;
static int (*main_function)(void);
static int main_result;
/* What the game's main thread calls when it goes on. */
static void (*main_calls)(void);

static void stop(const char* what) {
    fprintf(stderr, "port: %s\n", what);
    exit(3);
}

/* Gives thread its stack, the first time. */
static void give_stack(host_thread_t* thread) {
    int index = (int)(thread - threads);
    uint32_t addr = STACKS_ADDR + LOW_BYTES
        + (index == 0 ? 0 : MAIN_STACK_BYTES + (uint32_t)(index - 1) * (GUARD_BYTES + STACK_BYTES) + GUARD_BYTES);
    uint32_t bytes = index == 0 ? MAIN_STACK_BYTES : STACK_BYTES;
    char* stack = (char*)(uintptr_t)addr;
    if (thread->stack != NULL) {
        return;
    }
#ifdef _WIN32
    if (VirtualAlloc(stack, bytes, MEM_COMMIT, PAGE_READWRITE) != stack
        || VirtualAlloc(stack - GUARD_BYTES, GUARD_BYTES, MEM_COMMIT, PAGE_READWRITE | PAGE_GUARD)
            != stack - GUARD_BYTES) {
        stop("the system gives no stack for a thread where memory.c reserved them");
    }
#else
    if (mmap(stack, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != stack) {
        stop("the system gives no stack for a thread where memory.c reserved them");
    }
#endif
    thread->stack = stack;
    thread->stack_bytes = bytes;
}

/* What a thread runs on its own stack: the game's main thread runs
 * main_function once and goes back to the program; another one starts again
 * whenever its code returns, as on the PS1 a thread starts with its return
 * address at its own code. */
static void run(void) {
    if (running == &threads[0]) {
        main_result = main_function();
        running = &program;
#ifdef _WIN32
        SwitchToFiber(program.fiber);
#else
        setcontext(&program.context);
#endif
        stop("the program's thread does not go on");
    }
    for (;;) {
        running->code();
    }
}

#ifdef _WIN32
/* The thread environment block's field for the lowest address of the stack's
 * reservation, and what is left free at a stack's top: the 32 bytes a
 * function may write above its return address on 64-bit Windows, and what a
 * bridge reads above a call's own arguments there (bridge.h). */
#    ifdef _WIN64
enum { STACK_RESERVATION = 0x1478, TOP_BYTES = 0x100 };
#    else
enum { STACK_RESERVATION = 0xE0C, TOP_BYTES = 16 };
#    endif

/* The thread's information block, whose stack bounds and exception handler
 * chain belong to the stack the code runs on. */
static NT_TIB* information_block(void) {
    return (NT_TIB*)NtCurrentTeb();
}

/* Gives the system thread's stack bounds to the running thread's stack: its
 * top, its end and the lowest address of its reservation, the guard page, below
 * which the system never grows it. */
static void set_bounds(void) {
    NT_TIB* tib = information_block();
    tib->StackBase = running->stack + running->stack_bytes;
    tib->StackLimit = running->stack;
    *(void**)((char*)tib + STACK_RESERVATION) = running->stack - GUARD_BYTES;
}

/* The running thread on its own stack, with no exception handler of the
 * stack it leaves in the chain. */
static void __attribute__((noreturn, noinline)) on_own_stack(void) {
#    ifndef _WIN64
    information_block()->ExceptionList = (void*)-1;
#    endif
    set_bounds();
    run();
    stop("a thread of the game ends");
}

/* Where a fiber starts, on the system's stack: it moves to the thread's, 16
 * bytes aligned below its top, as GCC's code expects at a call. */
#    ifndef _WIN64
__attribute__((force_align_arg_pointer))
#    endif
static void CALLBACK start_fiber(void* thread) {
    host_thread_t* own = thread;
    char* top = own->stack + own->stack_bytes - TOP_BYTES;
#    ifdef _WIN64
    __asm__ volatile("movq %0, %%rsp\n\tcall *%1" : : "r"(top), "r"(on_own_stack) : "memory");
#    else
    __asm__ volatile("movl %0, %%esp\n\tcall *%1" : : "r"(top), "r"(on_own_stack) : "memory");
#    endif
}
#endif

/* Has thread start from its code when it next runs. */
static void prepare(host_thread_t* thread) {
    give_stack(thread);
#ifdef _WIN32
    if (thread->fiber != NULL) {
        DeleteFiber(thread->fiber);
    }
    thread->fiber = CreateFiberEx(0x1000, 0x10000, 0, start_fiber, thread);
    if (thread->fiber == NULL) {
        stop("the system makes no more fibers");
    }
#else
    getcontext(&thread->context);
    thread->context.uc_stack.ss_sp = thread->stack;
    thread->context.uc_stack.ss_size = thread->stack_bytes;
    thread->context.uc_link = NULL;
    makecontext(&thread->context, run, 0);
#endif
}

static void check_started(void) {
    if (running == NULL || running == &program) {
        stop("the game's threads are used before its main thread runs");
    }
}

/* Goes on with to: the thread the system switches to, whose bounds a fiber
 * sets again once it goes on itself. */
static void go_on(host_thread_t* to) {
    host_thread_t* from = running;
    running = to;
#ifdef _WIN32
    SwitchToFiber(to->fiber);
    if (running != &program) {
        set_bounds();
    }
#else
    swapcontext(&from->context, &to->context);
#endif
    (void)from;
}

int port_thread_run_main(int (*function)(void)) {
    if (running != NULL) {
        stop("the game's main thread runs twice");
    }
    running = &program;
#ifdef _WIN32
    program.fiber = ConvertThreadToFiber(NULL);
    if (program.fiber == NULL) {
        stop("the system makes no fiber of the program's thread");
    }
#endif
    main_function = function;
    threads[0].in_use = 1;
    thread_count = 1;
    prepare(&threads[0]);
    go_on(&threads[0]);
    return main_result;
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
    check_started();
    return running;
}

void* port_thread_new(void (*code)(void)) {
    host_thread_t* thread;
    check_started();
    thread = unused();
    if (thread == NULL && thread_count == THREADS_MAX) {
        find_unused();
        thread = unused();
        if (thread == NULL) {
            stop("the game has more threads than the stacks of its code hold");
        }
    }
    if (thread == NULL) {
        thread = &threads[thread_count++];
    }
    thread->in_use = 1;
    thread->code = (port_game_function_t)code;
    prepare(thread);
    return thread;
}

void port_thread_switch(void* thread) {
    host_thread_t* to = named((uint32_t)(uintptr_t)thread);
    check_started();
    if (to == NULL || to - threads >= thread_count) {
        stop("the game goes on with a thread it never started");
    }
    if (to != running) {
        go_on(to);
    }
    if (running == &threads[0] && main_calls != NULL) {
        void (*function)(void) = main_calls;
        main_calls = NULL;
        function();
    }
}

void port_thread_run_on_main(void (*function)(void)) {
    check_started();
    main_calls = function;
    port_thread_switch(&threads[0]);
}

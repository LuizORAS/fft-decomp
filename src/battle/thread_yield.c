#include "fft/battle_script.h"
#include "fft/port.h"
#include "fft/thread.h"

/* The C twin of thread_yield.s, which the port compiles: go on with the next running thread, after
 * its input. A slot's stack_pointer keeps its thread of the port's (src/port/threads.c). */
void thread_yield(void) {
    thread_t* thread = &g_threads[g_thread_current_id];

    thread->stack_pointer = port_thread_current();
    do {
        thread++;
        g_thread_current_id++;
        if (g_thread_current_id == THREAD_SLOT_COUNT) {
            g_thread_current_id = THREAD_SLOT_MAIN;
            break;
        }
    } while (thread->is_running == 0);
    battle_script_route_event_input();
    thread = &g_threads[g_thread_current_id];
    if (thread->stack_pointer == thread->stack_top) { /* as thread_start leaves it: the thread has not run */
        thread->stack_pointer = port_thread_new(thread->code_pointer);
    }
    port_thread_switch(thread->stack_pointer);
}

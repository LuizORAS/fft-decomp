#include "fft/thread.h"

/* The original entry is hand-assembled: its loads go through $at as a base register
 * (`lui at / move at,at / lw t0,off(at)`) and use fixed $t0/$t1 scratch registers and a trapping
 * `add`, none of which GCC emits. The directive emits no instructions; it silences the assembler's
 * warning about $at without .set noat. */
#ifndef PORT
__asm__(".set noat");
#endif

/* Return the running flag of the slot before the current thread's (from slot 0, the record
 * before the array). */
s32 world_thread_is_previous_running(void) {
/* The port reads it in C (QUIRKS.md). */
#ifdef PORT
    return g_threads[g_thread_current_id - 1].is_running;
#else
    register s32 thread_offset __asm__("$8");
    register thread_t* threads __asm__("$9");
    register thread_t* thread __asm__("$8");

    THREAD_LOAD_GLOBAL(thread_offset, g_thread_current_id);
    __asm__("nop\naddi $8,$8,-1\nsll $8,$8,10" : "=r"(thread_offset) : "0"(thread_offset));
    THREAD_LOAD_GLOBAL(threads, g_threads);
    __asm__("nop\nadd %0,%1,%2" : "=r"(thread) : "0"(thread_offset), "r"(threads));
    return thread->is_running;
#endif
}

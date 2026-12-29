#ifndef PORT_THREADS_H
#define PORT_THREADS_H
/* The host's side of the game's threads (threads.c), besides what it gives
 * the game's code (fft/port.h). */

/* Calls function on the game's main thread, whose stack lies with the other
 * threads' (memory.c's STACKS_ADDR), and returns what it returns, back on the
 * program's own stack. The game's threads exist only while it runs. */
int port_thread_run_main(int (*function)(void));

/* Calls function on the game's main thread, where the game loop runs; what
 * runs here does not go on unless function goes back to it. */
void port_thread_run_on_main(void (*function)(void));

#endif

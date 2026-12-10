#ifndef PORT_THREADS_H
#define PORT_THREADS_H
/* The host's side of the game's threads (threads.c), besides what it gives
 * the game's code (fft/port.h). */

/* Calls function on the program's own stack, where the game's main loop
 * runs; what runs here does not go on unless function goes back to it. */
void port_thread_run_on_main(void (*function)(void));

#endif

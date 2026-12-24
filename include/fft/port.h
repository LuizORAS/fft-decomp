#ifndef PORT_H
#define PORT_H

/* What the native port's platform (src/port/) gives the game's code under
 * PORT. */

/* reset */

/* Starts main_system_run_game_loop again, dropping every frame above the
 * program's main. Never returns. */
void port_restart_game_loop(void);

/* memory */

/* pointer, or the start of the PS1's RAM when it is null. Where the game reads through a null pointer
 * (QUIRKS.md), the PS1 gives it the BIOS's words there (port_loader_set_bios_words). */
void* port_ram_if_null(const void* pointer);

/* threads */

/* The threads of the host that run the game's, each on a stack of its own (src/port/threads.c). */

/* The one this code runs on. */
void* port_thread_current(void);
/* A new one, which calls code when it first runs, and again whenever code returns. */
void* port_thread_new(void (*code)(void));
/* Goes on with thread; returns when another goes on with this one. */
void port_thread_switch(void* thread);

/* time */

/* The console's time while the game spins until an interrupt changes what it
 * waits on: it runs to the next interrupt (src/port/main.c). */
void port_spin(void);

#endif

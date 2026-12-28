#ifndef PORT_PROGRAM_H
#define PORT_PROGRAM_H
/* The port's program: what make build EDITION=port writes for it from
 * target/ (link/native.c), and what main.c gives the traps and stops it
 * writes (link/traps.c). */
#include "bridge.h"

/* MAIN's main, the PS1 program's entry. */
extern const port_game_function_t port_game_main;
/* MAIN's game loop, which its main calls and the reset starts again. */
void PORT_GAME_CALL main_system_run_game_loop(void);
/* The marks around the game's code, the copies of its functions. */
extern char port_game_code_start[], port_game_code_end[];

/* Runs the game from its main (reset.c). */
void port_run_game(void);

/* Stops the game with the call that reached a trap or a stop: status 4. */
void port_trap(const char* call) __attribute__((noreturn));

#endif

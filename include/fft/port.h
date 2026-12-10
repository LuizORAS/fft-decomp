#ifndef PORT_H
#define PORT_H

/* What the native port's platform (src/port/) gives the game's code under
 * PORT. */

/* reset */

/* Starts main_system_run_game_loop again, dropping every frame above the
 * program's main. Never returns. */
void port_restart_game_loop(void);

#endif

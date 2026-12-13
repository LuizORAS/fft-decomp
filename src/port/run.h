#ifndef PORT_RUN_H
#define PORT_RUN_H
/* A run's script, from the program's options (main.c): the function where it
 * stops, the frames the game may show and the buttons it taps on the first
 * pad, as the emulator's runs tap them (tools/emulator.lua). */

/* Stops the program where the game calls the function `name`, a function
 * row's name or MODULE.NAME, with status 4 (port_trap). Returns 0, or -1 when
 * no function the port has a body for has that name, with the reason
 * printed. */
int port_run_stop_at(const char* name);

/* Ends the program with status 5 when the game has shown `frames` frames
 * without reaching where it stops. */
void port_run_set_frames(unsigned int frames);

/* Taps `buttons`, a comma-separated list of the pad's buttons (start,
 * select, up, down, left, right, cross, circle, square, triangle, l1, l2, r1,
 * r2), in turn from the first frame: one every 24 frames, held 4. Returns 0,
 * or -1 on a name it does not know, with the reason printed. */
int port_run_tap(const char* buttons);

/* Starts the script: from here each frame the game shows counts. */
void port_run_start(void);

#endif

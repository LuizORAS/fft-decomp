#ifndef PORT_RUN_H
#define PORT_RUN_H
/* A run's script, from the program's options (main.c): the function where it
 * stops, the frames the game may show, the buttons it taps on the first pad,
 * as the emulator's runs tap them (tools/emulator.lua), the steps of a route
 * as the smoke's sessions take them (tools/smoke.lua), the settings it changes
 * while the game runs, and the files where it writes the picture the TV
 * shows. */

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

/* Writes the picture the TV shows to `file`, a PNG, where the run ends with
 * status 4 or 5 (port_run_shot). */
void port_run_set_shot(const char* file);

/* Writes the picture the TV shows, the display area of PSY-Z's VRAM in the
 * display's mode, to the file port_run_set_shot names, if any, and prints
 * nothing, save the reason when it cannot. */
void port_run_shot(void);

/* Adds a step to the route: `step` is FUNCTION:BUTTONS:FRAMES, where
 * FUNCTION is a function row's name or MODULE.NAME that names one function
 * (none: the step is reached at once) and BUTTONS a comma-separated list as
 * port_run_tap takes it. From the step's first frame the pad taps BUTTONS
 * until the game calls FUNCTION, then is released for FRAMES frames; then
 * the step's picture (port_run_set_shots) and the next step. The run ends
 * with status 4 (port_trap) when the last step ends. Returns 0, or -1 with
 * the reason printed. */
int port_run_add_step(const char* step);

/* Writes each step's picture, the TV's at its end, to dir/step-NN.png, NN
 * its number from 01. */
void port_run_set_shots(const char* dir);

/* Changes a setting while the game runs: `text` is WHEN:NAME=on or
 * WHEN:NAME=off, where WHEN is a frame's number, or stepN for the end of the
 * route's step N, after its picture, and the rest a setting as
 * port_settings_set takes it (settings.h). Returns 0, or -1 with the reason
 * printed. */
int port_run_add_setting(const char* text);

/* On each turn of a player's unit the pad walks the turn menu to Wait and
 * chooses it, as the smoke's Orbonne session does. Returns 0, or -1 with the
 * reason printed when --battle-auto chose the turns already. */
int port_run_set_battle_wait(void);

/* On each turn of a player's unit the pad chooses Auto-battle, then Save
 * fading life, as the smoke's Gariland battle does. Returns 0, or -1 with
 * the reason printed when --battle-wait chose the turns already. */
int port_run_set_battle_auto(void);

/* On ATTACK.OUT's deployment screen the pad fills the squad, then begins the
 * battle, as the smoke's Gariland battle does. */
void port_run_set_battle_deploy(void);

/* Once the world map's cursor has been free for a second, the pad opens
 * WORLD's menu and chooses Formation, as the smoke's world map session does;
 * until then the step's taps close the map's messages, and from the next step
 * on they go on as each step says. */
void port_run_set_world_formation(void);

/* The battle's first effect request plays the effect of `ability`, an id as
 * strtoul reads it (the smoke plays Cure 4's, 0x004, to run an effect file's
 * code). Returns 0, or -1 with the reason printed. */
int port_run_set_battle_effect(const char* ability);

/* Starts the script: from here each frame the game shows counts. Returns 0,
 * or -1 with the reason printed. */
int port_run_start(void);

#endif

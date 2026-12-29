/* The replay of an emulator's trace (make port-replay): the game runs on
 * PSY-Z's replay clock and takes from make trace's events.txt what the
 * console gave the emulator's run, each in its place among the game's calls,
 * which must be the trace's, in its order. */
#ifndef PORT_REPLAY_H
#define PORT_REPLAY_H

/* Reads DIR/events.txt and DIR/names.tsv (the link of the trace's disc) and
 * writes the game's RAM at each of its waits to DIR/ram.bin, in make trace's
 * form, and to DIR/reads.txt each CdRead that spans waits (its buffer, and
 * the waits that hold it partly read). 0, or -1 with the reason printed.
 * The program ends with status 0 at the trace's end and 6 where the game
 * parts from it. */
int port_replay_start(const char* dir);

/* The game spins until an interrupt comes (port_spin): the interrupts the
 * trace places before the game's next call it records. */
void port_replay_spin(void);

#endif

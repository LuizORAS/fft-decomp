#ifndef PORT_MEMORY_H
#define PORT_MEMORY_H
/* The PS1's memory in the port: its RAM and scratchpad at their own
 * addresses, and the fault handler for the RAM's mirrors (memory.c). */
#include <stdint.h>

#define RAM_ADDR  0x80000000u
#define RAM_BYTES 0x200000u

/* The stacks of the game's code (threads.c), past the RAM's mirrors and in
 * the 16 MiB from 0x80000000 that a list's 24-bit address reaches: the game
 * builds primitives and ordering tables on its stacks. */
#define STACKS_ADDR 0x80800000u
#define STACKS_END  0x81000000u

/* Maps the RAM and the scratchpad, reserves the stacks' addresses and
 * installs the fault handler; 0 when the system holds one of their
 * addresses, after saying which. */
int port_memory_init(void);
/* Adds the code in [start, end) to the game's, whose faults the handler
 * takes. */
void port_memory_add_game_code(const void* start, const void* end);
/* Whether the game's code holds address. */
int port_memory_is_game_code(uintptr_t address);
/* Copies up to max of the places reported so far and returns their count. */
int port_memory_reported(uint32_t* places, int max);
/* Writes size bytes over the program's code at `at` (a run's stop, run.c);
 * 0 when the system refuses. */
int port_memory_write_code(void* at, const void* bytes, uint32_t size);

#endif

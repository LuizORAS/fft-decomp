#ifndef PORT_MEMORY_H
#define PORT_MEMORY_H
/* The PS1's memory in the port: its RAM and scratchpad at their own
 * addresses, and the fault handler for the RAM's mirrors (memory.c). */
#include <stdint.h>

#define RAM_ADDR  0x80000000u
#define RAM_BYTES 0x200000u

/* Maps the RAM and the scratchpad and installs the fault handler; 0 when the
 * system holds one of their addresses, after saying which. */
int port_memory_init(void);
/* Adds the code in [start, end) to the game's, whose faults the handler
 * takes. */
void port_memory_add_game_code(const void* start, const void* end);
/* Copies up to max of the places reported so far and returns their count. */
int port_memory_reported(uint32_t* places, int max);

#endif

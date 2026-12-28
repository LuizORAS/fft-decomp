/* The functions PSY-Z calls back in a 64-bit Windows program (bridge.h):
 * each of the game's gets one of these, with Microsoft's calling convention,
 * the first time the game gives it to PSY-Z. */
#include "bridge.h"

#if defined(_WIN32) && defined(__x86_64__)
#    include <stdio.h>
#    include <stdlib.h>

#    include "memory.h"

typedef PORT_GAME_CALL uint64_t (*game_function_t)(uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint64_t (*host_function_t)(uint32_t, uint32_t, uint32_t, uint32_t);

enum { CALLBACKS = 24 };
static game_function_t called[CALLBACKS];

#    define CALLBACK(i)                                                                                                \
        static uint64_t callback_##i(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {                                 \
            return called[i](a, b, c, d);                                                                              \
        }
#    define NAMED(i)             callback_##i,
#    define CALLBACKS_8(EACH, t) EACH(t##0) EACH(t##1) EACH(t##2) EACH(t##3) EACH(t##4) EACH(t##5) EACH(t##6) EACH(t##7)
/* Octal digits: 00 to 27 are 0 to 23. */
CALLBACKS_8(CALLBACK, 0)
CALLBACKS_8(CALLBACK, 01)
CALLBACKS_8(CALLBACK, 02)

static const host_function_t callbacks[CALLBACKS]
    = { CALLBACKS_8(NAMED, 0) CALLBACKS_8(NAMED, 01) CALLBACKS_8(NAMED, 02) };

uint64_t port_bridge_callback(uint32_t address) {
    int i;
    if (!port_memory_is_game_code(address)) {
        return address;
    }
    for (i = 0; i < CALLBACKS && called[i]; i++) {
        if ((uintptr_t)called[i] == address) {
            return (uintptr_t)callbacks[i];
        }
    }
    if (i == CALLBACKS) {
        fprintf(stderr, "port: the game gives PSY-Z more functions to call back than bridge.c has\n");
        exit(3);
    }
    called[i] = (game_function_t)(uintptr_t)address;
    return (uintptr_t)callbacks[i];
}

uint64_t port_bridge_called_back(uint64_t value) {
    int i;
    for (i = 0; i < CALLBACKS && called[i]; i++) {
        if ((uintptr_t)callbacks[i] == value) {
            return (uintptr_t)called[i];
        }
    }
    return value;
}
#endif

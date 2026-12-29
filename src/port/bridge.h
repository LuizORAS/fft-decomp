#ifndef PORT_BRIDGE_H
#define PORT_BRIDGE_H
/* Calls between the game's code and the rest of a program for 64-bit Windows.
 * GCC gives code with 4-byte pointers the System V calling convention alone,
 * and Windows, PSY-Z, SDL3 and the platform layer use Microsoft's: another
 * place for each argument, 32 bytes a function may write above its return
 * address, and other registers a call keeps. So each function of theirs the
 * game's code names is a bridge there, bridge.NAME (link/bridges.c, which
 * make build EDITION=port writes with the macros below), each function of the
 * game that PSY-Z calls back goes through one of bridge.c's, and the platform
 * layer calls the game's code as PORT_GAME_CALL. Elsewhere the convention is
 * one, and nothing here does anything. */
#include <stdint.h>

#if defined(_WIN32) && defined(__x86_64__)
/* A function with the calling convention of the game's code. */
#    define PORT_GAME_CALL __attribute__((sysv_abi))
/* What the game's code calls a function outside it. */
#    define PORT_BRIDGE_PREFIX "bridge."

/* A bridge to the function name, of up to 7 arguments: the game's are words
 * of 4 bytes, which a pointer's upper half and Microsoft's convention take as
 * zeros. */
#    define PORT_BRIDGE_TO_(n, name, A, B, C, D, result)                                                               \
        uint64_t port_host_##n(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t) __asm__(name);    \
        PORT_GAME_CALL uint64_t port_bridge_##n(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e,            \
            uint32_t f, uint32_t g) __asm__(PORT_BRIDGE_PREFIX name);                                                  \
        PORT_GAME_CALL uint64_t port_bridge_##n(                                                                       \
            uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {                      \
            return result(port_host_##n(A, B, C, D, e, f, g));                                                         \
        }
#    define PORT_BRIDGE(n, name) PORT_BRIDGE_TO_(n, name, a, b, c, d, )

/* A bridge to a function that takes a function of the game to call back, as
 * its first argument, its second or its fourth, and returns the one it had. */
#    define PORT_BRIDGE_CALLBACK_1(n, name)                                                                            \
        PORT_BRIDGE_TO_(n, name, port_bridge_callback(a), b, c, d, port_bridge_called_back)
#    define PORT_BRIDGE_CALLBACK_2(n, name)                                                                            \
        PORT_BRIDGE_TO_(n, name, a, port_bridge_callback(b), c, d, port_bridge_called_back)
#    define PORT_BRIDGE_CALLBACK_4(n, name)                                                                            \
        PORT_BRIDGE_TO_(n, name, a, b, c, port_bridge_callback(d), port_bridge_called_back)

/* A bridge to a function that takes as many arguments as it is given
 * (printf), up to 22. */
#    define PORT_BRIDGE_VARIADIC(n, name)                                                                              \
        uint64_t port_host_##n(uint64_t, ...) __asm__(name);                                                           \
        PORT_GAME_CALL uint64_t port_bridge_##n(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e,            \
            uint32_t f, uint32_t g, uint32_t h, uint32_t i, uint32_t j, uint32_t k, uint32_t l, uint32_t m,            \
            uint32_t o, uint32_t p, uint32_t q, uint32_t r, uint32_t s, uint32_t t, uint32_t u, uint32_t v,            \
            uint32_t w) __asm__(PORT_BRIDGE_PREFIX name);                                                              \
        PORT_GAME_CALL uint64_t port_bridge_##n(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e,            \
            uint32_t f, uint32_t g, uint32_t h, uint32_t i, uint32_t j, uint32_t k, uint32_t l, uint32_t m,            \
            uint32_t o, uint32_t p, uint32_t q, uint32_t r, uint32_t s, uint32_t t, uint32_t u, uint32_t v,            \
            uint32_t w) {                                                                                              \
            return port_host_##n((uint64_t)a, (uint64_t)b, (uint64_t)c, (uint64_t)d, (uint64_t)e, (uint64_t)f,         \
                (uint64_t)g, (uint64_t)h, (uint64_t)i, (uint64_t)j, (uint64_t)k, (uint64_t)l, (uint64_t)m,             \
                (uint64_t)o, (uint64_t)p, (uint64_t)q, (uint64_t)r, (uint64_t)s, (uint64_t)t, (uint64_t)u,             \
                (uint64_t)v, (uint64_t)w);                                                                             \
        }

/* What PSY-Z calls for the game's function at address: one of bridge.c's
 * functions, or address itself when it is no code of the game's. */
uint64_t port_bridge_callback(uint32_t address);
/* The game's function that value, what PSY-Z returned, calls, or value. */
uint64_t port_bridge_called_back(uint64_t value);
#else
#    define PORT_GAME_CALL
#    define PORT_BRIDGE_PREFIX ""
static inline uint64_t port_bridge_called_back(uint64_t value) {
    return value;
}
#endif

/* A function of the game's, called from outside its code. */
typedef void(PORT_GAME_CALL* port_game_function_t)(void);

#endif

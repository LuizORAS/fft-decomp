#include "fft/thread.h"

/* The C twin of thread_call_on_main_stack.s, which the port compiles: call g_thread_call_target with the caller's
 * arguments, at most four, where it is, since a thread of the port has a stack large enough. */
s32 thread_call_on_main_stack(s32 first, s32 second, s32 third, s32 fourth) {
    return ((s32 (*)(s32, s32, s32, s32))g_thread_call_target)(first, second, third, fourth);
}

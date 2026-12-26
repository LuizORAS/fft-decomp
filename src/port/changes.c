/* Which version of each function the Developer's Cut changes runs
 * (changes.h). */
#include "changes.h"

void port_changes_set_all(int original) {
    int index;

    for (index = 0; index < port_changed_function_count; index++) {
        const port_changed_function_t* function = &port_changed_functions[index];
        port_changed_targets[index] = original ? function->original : function->changed;
    }
}

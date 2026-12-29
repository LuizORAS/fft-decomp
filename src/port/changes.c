/* The switches of the Developer's Cut's changes (changes.h). */
#include "changes.h"

#include <string.h>

/* Whether `name` turns the switch at index: its own name, its group's or "all". */
static int turns(const char* name, int index) {
    const port_switch_t* s = &port_switches[index];
    return strcmp(name, s->name) == 0 || strcmp(name, port_switch_groups[s->group].name) == 0
        || strcmp(name, "all") == 0;
}

int port_changes_known(const char* name) {
    int index;

    for (index = 0; index < port_switch_count; index++) {
        if (turns(name, index)) {
            return 1;
        }
    }
    return 0;
}

int port_changes_set(const char* name, int on) {
    int index;

    if (!port_changes_known(name)) {
        return -1;
    }
    for (index = 0; index < port_switch_count; index++) {
        if (turns(name, index)) {
            port_switch_on[index] = on != 0;
        }
    }
    for (index = 0; index < port_changed_function_count; index++) {
        const port_changed_function_t* function = &port_changed_functions[index];
        port_changed_targets[index] = port_switch_on[function->switch_index] ? function->changed : function->original;
    }
    return 0;
}

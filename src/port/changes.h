#ifndef PORT_CHANGES_H
#define PORT_CHANGES_H
/* The functions the Developer's Cut changes, each in the program twice: as
 * the Developer's Cut has it and as the original game does. A changed
 * function's own name is a jump to the version picked, so its callers and
 * the data words that hold its address follow the pick. make build
 * EDITION=port writes the table and the jumps from target/ (link/native.c). */

/* A function row an option changes: its row in the loader's table
 * (loader_table.h) and its two versions. */
typedef struct port_changed_function {
    int row;
    void (*changed)(void);
    void (*original)(void);
} port_changed_function_t;

extern const port_changed_function_t port_changed_functions[];
extern const int port_changed_function_count;
/* The version each function's jump goes to, in the table's order: at first the Developer's Cut's. */
extern void (*port_changed_targets[])(void);

/* Picks one version of every changed function: the original game's when original is set, else the
 * Developer's Cut's. A call already running goes on in the version it started in. */
void port_changes_set_all(int original);

#endif

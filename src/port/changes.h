#ifndef PORT_CHANGES_H
#define PORT_CHANGES_H
/* The Developer's Cut's changes to the game, which the port turns on and off
 * while it runs. Each function they change is in the program twice: as the
 * Developer's Cut has it and as the original game does. Its own name is a
 * jump to the version picked, so its callers and the data words that hold
 * its address follow the pick. The bytes they change in the disc's files are
 * the loader's (loader.h). A switch turns the functions and the edits that go
 * together (target/switches.yaml), alone, with its group or with all. make
 * build EDITION=port writes the switches from target/ (switches.c), and the
 * functions with their jumps once the game is compiled (link/native.c). */

/* When a switch's change takes effect in a running game. */
typedef enum port_switch_when {
    PORT_SWITCH_NOW,    /* the next time the game calls the function */
    PORT_SWITCH_BATTLE, /* by the next battle */
    PORT_SWITCH_SCREEN, /* the next time its screen opens */
    PORT_SWITCH_LOAD,   /* the next time the game reads the file it edits */
    PORT_SWITCH_RESTART /* the next time the program starts */
} port_switch_when_e;

typedef struct port_switch_group {
    const char* name;
    const char* title;
} port_switch_group_t;

typedef struct port_switch {
    const char* name;
    int group; /* in port_switch_groups */
    port_switch_when_e when;
    const char* title; /* what the game does with it on */
} port_switch_t;

/* A function row an option changes: its row in the loader's table
 * (loader_table.h), its switch and its two versions. */
typedef struct port_changed_function {
    int row;
    int switch_index; /* in port_switches */
    void (*changed)(void);
    void (*original)(void);
} port_changed_function_t;

extern const port_switch_group_t port_switch_groups[];
extern const int port_switch_group_count;
/* The switches, those of each group together, and which are on: at first all. */
extern const port_switch_t port_switches[];
extern const int port_switch_count;
extern int port_switch_on[];

extern const port_changed_function_t port_changed_functions[];
extern const int port_changed_function_count;
/* The version each function's jump goes to, in the table's order: at first the Developer's Cut's. */
extern void (*port_changed_targets[])(void);

/* Whether `name` names a switch, a group or, as "all", every switch. */
int port_changes_known(const char* name);

/* Turns the switch or the group `name` on or off, or every switch for "all", and picks the version
 * of each function it holds: the Developer's Cut's when on, else the original game's. A call
 * already running goes on in the version it started in, and an edit follows from the next read of
 * its file. Returns 0, or -1 when nothing has that name. */
int port_changes_set(const char* name, int on);

#endif

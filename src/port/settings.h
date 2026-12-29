#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H
/* The program's settings: which of the Developer's Cut's changes are on
 * (changes.h). They come from a text file, settings.txt beside the program,
 * then from the command line, which has the last word. A line of the file is
 *
 *   NAME = on      or      NAME = off
 *
 * where NAME is a switch, a group of them or all; what follows a # is a
 * comment. The lines count in order, so the last one to name a switch
 * decides. What no line names is on, as in the Developer's Cut, and so is
 * everything without the file. The file never goes on the memory card. */

/* Reads the settings file `file`, or settings.txt beside the program when it is NULL, which need
 * not be there. A line it does not understand is reported and left out. Returns 0, or -1 when
 * `file` cannot be read, with the reason printed. */
int port_settings_read(const char* file);

/* Takes a setting of the command line, NAME=on or NAME=off, and prints what it turned: the
 * functions of a switch by name, a group's by count, and the data edits. Returns 0, or -1 with the
 * reason printed. */
int port_settings_set(const char* text);

/* Whether `text` is a setting port_settings_set takes; prints the reason when it is not. */
int port_settings_check(const char* text);

/* Prints which switches are on. */
void port_settings_report(void);

/* Writes every switch as it stands on the standard output, in the form of a settings file, with
 * what each does and when a change of it takes effect. */
void port_settings_list(void);

#endif

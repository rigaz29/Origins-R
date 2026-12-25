#ifndef ORIGINS_GAME_MENU_H
#define ORIGINS_GAME_MENU_H
#include <stddef.h>
/* The menu over the running game (game_menu.cpp). */

/* Once, after the settings are loaded and before the title starts. */
void origins_menu_start(int program);
/* An English text in the menu's language, for other threads. */
void origins_menu_text(const char* en, char* out, size_t cap);
/* It is up. */
int origins_menu_open(void);
/* The process is about to end: keeps a change made a moment ago. */
void origins_menu_quit(void);

#endif

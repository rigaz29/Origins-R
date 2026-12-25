#ifndef ORIGINS_GAME_MENU_H
#define ORIGINS_GAME_MENU_H
/* The menu over the running game (game_menu.cpp). */

/* Once, after the settings are loaded and before the title starts. */
void origins_menu_start(void);
/* It is up. */
int origins_menu_open(void);
/* The process is about to end: keeps a change made a moment ago. */
void origins_menu_quit(void);

#endif

#ifndef ORIGINS_SESSION_H
#define ORIGINS_SESSION_H
/* Where the port's files are, the player's disc, and a game run from the launcher (session.cpp). */
#include <stddef.h>
#include <string>

/* sys_game_process_exitspawn2 under a supervisor: the program ends with this and the next one's number (stubs.cpp). */
#define ORIGINS_EXIT_SPAWN 0x4F520000u

extern "C" int origins_program_index(const char* name);          /* "menu", "coo", "gos": 0, 1, 2; -1 */
extern "C" const char* origins_program_name(int program);

/* The variables scripts/origins.py run sets, for a start without it: each only if it is not there yet. */
void session_environment(void);
/* The folder with vfs, gamedata, game-code, mods, logs and origins-r.ini: RECOMPLAUNCHER_DATA if that is set, the
 * executable's own if it has portable.txt or a gamedata folder, in a source tree the one above, else
 * %LOCALAPPDATA%\Origins-R. */
const wchar_t* session_home(void);

enum { DISC_OK, DISC_NONE, DISC_MISSING, DISC_MOUNT, DISC_OTHER, DISC_LINK };
/* The game's files behind vfs/PS3_GAME. An image Windows has forgotten since a restart is mounted again, read-only;
 * without one known: DISC_NONE. The others: the file is gone, Windows does not mount it, it is another game, the link
 * cannot be made. Takes a second or two when it mounts. */
int session_disc(void);
/* The image or folder the player picked: kept (gamedata/disc.txt) if it is this game's. */
int session_disc_use(const wchar_t* path);
/* The one kept, "" for none. */
const wchar_t* session_disc_path(void);
/* The PS3_GAME behind it, once one of the two has said DISC_OK. */
std::wstring session_game(void);
/* The three decrypted programs are there. */
int session_programs_ready(void);

/* Runs a program and those it goes on to, in one log, until the last has ended; blocking. shown is called from here once
 * each program has its window. x, y: a point of the monitor to open on. The exit code, or -1 if it could not start. */
long long session_play(int program, int x, int y, void (*shown)(void));

#endif

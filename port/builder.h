#ifndef ORIGINS_BUILDER_H
#define ORIGINS_BUILDER_H
/* The games' code, which a release builds on the player's PC from their own disc (builder.cpp). */
#include <string>

enum { CODE_READY,    /* the three DLLs are there, for this program */
       CODE_NONE,     /* not built yet, or not whole */
       CODE_OLD,      /* built for another version */
       CODE_NO_KIT }; /* not there, and no kit folder to build them with */
int builder_code(void);

struct Build {
    bool running, stopped;
    int permille, left;        /* how far, and the seconds left, -1 while that is not known */
    std::string what, error;   /* the step it is at; why it ended without the code */
    std::string wrong;         /* "game" or "rpcs3" when that is because of the player's file */
};
Build builder_state(void);

/* Runs the Kit's build (scripts/kit.py). rpcs3: an rpcs3.exe to decrypt with, L"download", or L"" when that is done.
 * changed is called from another thread whenever builder_state has something new. */
bool builder_start(const std::wstring& rpcs3, void (*changed)(void));
void builder_stop(void);     /* what is done is kept: the next build goes on from there */
std::wstring builder_log(void);

/* --prepare: the same without a window, for a launcher that asked for the disc and rpcs3.exe itself. It prints what
 * RecompLauncher reads: "progress <0 to 1> <what>" and "wrong-input game|rpcs3 <why>". An empty path is one not given.
 * The exit code: 0 once everything is there, which it says at once when it already is. */
int builder_prepare(const std::wstring& disc, const std::wstring& rpcs3);

#endif

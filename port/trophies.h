#ifndef ORIGINS_TROPHIES_H
#define ORIGINS_TROPHIES_H
/* The trophies of the two games (trophies.cpp). The runtime's sceNpTrophy reads each set from the game's own TROPHY.TRP
 * and keeps what is won beside the saves. */
#include "libs/network/trophy_set.h"

enum { TROPHIES_COO, TROPHIES_GOS, TROPHY_SETS };

struct Trophies {
    PS3TrophySet set;
    unsigned char won[PS3_TROPHY_SET_MAX];
    long long when[PS3_TROPHY_SET_MAX];   /* Unix seconds, 0 if not known */
    int won_n;
};

/* Before the title starts: a notice over the picture for each trophy won. ORIGINS_TROPHY_DEMO=0,5 shows the notices of
 * those of the running game at once and wins nothing. */
void origins_trophies_start(int program);

/* One game's set, in the language the games run in, and what is won of it so far. 0 if the set was read. */
int origins_trophies_read(int which, Trophies* t);

/* A trophy's picture, w x h RGBA with straight alpha, for origins_trophy_icon_free; NULL if it has none. */
unsigned char* origins_trophy_icon(const char* trp, int id, int* w, int* h);
void origins_trophy_icon_free(unsigned char* rgba);

#endif

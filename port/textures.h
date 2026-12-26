#ifndef ORIGINS_TEXTURES_H
#define ORIGINS_TEXTURES_H
/* Mods: the player's own pictures in place of the games' textures (textures.cpp, docs/MODS.md). */
#include <string>
#include <vector>

struct Mod {
    std::wstring name;         /* its folder's */
    bool on;
    int pictures;
    unsigned long long bytes;  /* of their files */
};
/* mods, beside the settings: a folder for each mod. */
std::wstring origins_mods_folder(void);
/* The mods there, by name. */
std::vector<Mod> origins_mods(void);
/* Keeps it in the settings ([mods] off); a game reads that when it starts. */
void origins_mod_switch(const std::wstring& name, bool on);

/* The backend's texture hooks, of the mods and of the button pictures; before the backend starts. program: 1 Chains of
 * Olympus, 2 Ghost of Sparta, 0 the disc's menu. */
extern "C" void origins_textures_start(int program);

#endif

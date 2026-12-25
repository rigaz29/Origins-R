/*
 * Origins-R -- the cheats ([cheats] in origins-r.ini, all off without it)
 *
 * Both games run on one engine, so a cheat is one function here and an address or an offset per game. What the games are
 * made of: an object has a list of components at +0x24 (their number at +0x38), and each component starts with its vtable
 * and has its object at +0x4C. CHealthComponent keeps the health at +0x64 and the most it can be at +0x70. A hit on
 * anything comes to one function (Chains of Olympus func_000508E8, Ghost of Sparta func_00058160), which copies the hit to
 * +0x9C, its kind at +0xA0 and who it is from at +0x7C, and takes what it costs off the health. Kratos is the object with a
 * CDaxxPlayerComponent, an enemy one with a CDaxxAgentComponent, a boss one with a CDaxxBossComponent, and what is left
 * (urns, chests, doors) has neither: scripts may wait for those, so the cheats leave them alone.
 *
 * CDaxxInventoryComponent has the red orbs (an integer), the magic (a float) and a flag with which the games themselves
 * take no magic for a spell. What can be bought is a list of upgrade chains there; the magic meter's gives the most there
 * can be at the level it has.
 *
 * scripts/hooks_coo.json and hooks_gos.json have the lifted code call these before the instructions named there. The
 * settings are read each time, so the F1 menu changes a cheat while the game runs.
 */
#include "ppu_context.h"
#include "ps3emu/ps3_settings.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" uint32_t vm_read32(uint64_t addr);
extern "C" void vm_write32(uint64_t addr, uint32_t value);

namespace {

struct Game {
    uint32_t hit;            /* the hook in the damage function: what tells the games apart */
    int hit_reg;             /* the health component there */
    uint32_t player, agent, boss[2];   /* vtables */
    uint32_t orbs, magic, flags, magic_chain;   /* in the inventory */
};
const Game GAMES[] = {
    { 0x00050B8C, 28, 0x00496618, 0x00499CF8, { 0x00499E08, 0 }, 0xD4, 0xD8, 0xDC, 0xB8 },
    { 0x000584A4, 22, 0x0062DC38, 0x00635FA0, { 0x006360F8, 0x00636E38 }, 0xF0, 0xF4, 0xF8, 0xC0 },
};
const uint32_t INVENTORY_FRAME[] = { 0x00150DE8, 0x00219324 };
const uint32_t MAX_ORBS = 999999;   /* where Ghost of Sparta stops counting */
const uint32_t NO_MAGIC_COST = 1;
/* Kinds of hit that take all there is, whatever it is: the end of a grab, a scripted death. */
const uint32_t KILLS[] = { 0x0A423914, 0x831EE3D6 };

enum Kind { NOBODY, KRATOS, ENEMY, BOSS, THING };

bool on_heap(uint32_t a) { return a >= 0x10000000u && a < 0x40000000u; }
float read_float(uint32_t a) { const uint32_t v = vm_read32(a); float f; memcpy(&f, &v, 4); return f; }
void write_float(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); vm_write32(a, v); }

bool on(const char* key) { return ps3_settings_bool("cheats", key, NULL, 0) != 0; }
float scale(const char* key)
{
    const float f = (float)atof(ps3_settings_str("cheats", key, NULL, "1"));
    return f >= 0 && f <= 100 ? f : 1;
}

Kind kind(const Game& g, uint32_t object)
{
    if (!on_heap(object)) return NOBODY;
    const uint32_t list = vm_read32(object + 0x24), n = vm_read32(object + 0x38);
    if (!on_heap(list) || n > 512) return NOBODY;
    Kind k = THING;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t c = vm_read32(list + 4 * i);
        const uint32_t vt = on_heap(c) ? vm_read32(c) : 0;
        if (vt == g.player) return KRATOS;
        if (vt && (vt == g.boss[0] || vt == g.boss[1])) return BOSS;
        if (vt == g.agent) k = ENEMY;
    }
    return k;
}

/* What a hit takes, from what it would. */
float hit(const Game& g, uint32_t health, float amount)
{
    static const bool log = getenv("ORIGINS_CHEAT_LOG") != NULL;
    const Kind whom = kind(g, vm_read32(health + 0x4C));
    const uint32_t type = vm_read32(health + 0xA0), from = vm_read32(health + 0x7C);
    float out = amount;
    if (whom == KRATOS) {
        if (type != KILLS[0] && type != KILLS[1]) out *= scale("damage_taken");
    } else if ((whom == ENEMY || whom == BOSS) && kind(g, from) == KRATOS) {
        if (ps3_settings_ieq(ps3_settings_str("cheats", "damage_dealt", NULL, "1"), "kill")) {
            /* A boss's fight goes by its health, step by step: large hits, not all of it at once. */
            const float all = read_float(health + 0x64);
            out = whom == BOSS ? amount * 5 : amount > all ? amount : all;
        } else
            out *= scale("damage_dealt");
    }
    if (log) {
        const uint32_t by = vm_read32(health + 0x88);
        printf("[cheats] hit: on %d (object %08X, health %.2f), kind %08X, from %08X (%d) by %08X (%d): %.3f -> %.3f\n", whom,
               vm_read32(health + 0x4C), read_float(health + 0x64), type, from, kind(g, from), by, kind(g, by), amount, out);
    }
    return out;
}

}  // namespace

/* The damage function, before the health is lowered by f31. */
extern "C" void origins_cheat_hit(ppu_context* ctx, uint32_t addr)
{
    const Game& g = GAMES[addr != GAMES[0].hit];
    ctx->fpr[31] = hit(g, (uint32_t)ctx->gpr[g.hit_reg], (float)ctx->fpr[31]);
}

/* Ghost of Sparta's fire, which goes on burning after the hit: each frame's share. */
extern "C" void origins_cheat_burn(ppu_context* ctx, uint32_t)
{
    ctx->fpr[31] = hit(GAMES[1], (uint32_t)ctx->gpr[27], (float)ctx->fpr[31]);
}

/* Red orbs coming in: r4 what of, 0 for red orbs, and r5 how many. */
extern "C" void origins_cheat_orbs(ppu_context* ctx, uint32_t)
{
    if ((uint32_t)ctx->gpr[4]) return;
    const float by = scale("orbs_gain");
    const uint32_t n = (uint32_t)ctx->gpr[5];
    if (by != 1 && n < MAX_ORBS) ctx->gpr[5] = (uint32_t)(n * by);
}

/* The inventory, r3, each frame, before the meters on the screen are given what is in it. */
extern "C" void origins_cheat_inventory(ppu_context* ctx, uint32_t addr)
{
    static uint32_t s_free;   /* the inventory this gave the flag to */
    const Game& g = GAMES[addr != INVENTORY_FRAME[0]];
    const uint32_t inv = (uint32_t)ctx->gpr[3];
    if (on("max_orbs") && vm_read32(inv + g.orbs) < MAX_ORBS) vm_write32(inv + g.orbs, MAX_ORBS);
    const uint32_t flags = vm_read32(inv + g.flags);
    if (on("infinite_magic")) {
        if (!(flags & NO_MAGIC_COST)) { vm_write32(inv + g.flags, flags | NO_MAGIC_COST); s_free = inv; }
        const uint32_t chain = vm_read32(inv + g.magic_chain);
        if (on_heap(chain)) {
            int32_t level = (int32_t)vm_read32(chain + 8);
            const int32_t last = (int32_t)vm_read32(chain + 0x14);
            const uint32_t table = vm_read32(chain + 0x24);
            if (level > last) level = last;
            if (level >= 0 && table) {   /* the program's own data, not the heap */
                const float most = read_float(table + 4 * level);
                if (read_float(inv + g.magic) < most) write_float(inv + g.magic, most);
            }
        }
    } else if (s_free) {
        if (s_free == inv) vm_write32(inv + g.flags, flags & ~NO_MAGIC_COST);
        s_free = 0;
    }
}

/* Ghost of Sparta: the fire of the blades, each frame. r3 has what is left of it at +0x170 and the most at +0x174. */
extern "C" void origins_cheat_fire(ppu_context* ctx, uint32_t)
{
    const uint32_t c = (uint32_t)ctx->gpr[3];
    if (on("infinite_fire") && read_float(c + 0x170) < read_float(c + 0x174)) vm_write32(c + 0x170, vm_read32(c + 0x174));
}

/*
 * Origins-R -- quick time events that answer themselves (cheats.auto_qte: off, mash or all)
 *
 * Both games keep a finisher, a boss's or a door's events as steps of a CDaxxCSScriptComponent, and each kind of step has
 * a function that asks the controller each frame: a press in a window of time, a button pressed again and again, one held,
 * a stick turned once round or kept turning; Ghost of Sparta has a few more. scripts/hooks_coo.json and hooks_gos.json have
 * the lifted code come here right after it asked, and this puts the answer of a player who does it right in its place. So
 * the pictures, the sounds and what follows are the game's own. With "mash" only buttons pressed again and again are answered.
 *
 * Left to the player: what starts an event (the button over a weakened enemy's head), choices (which attack on an enemy
 * held, where to throw it), and in Ghost of Sparta what the game's data marks as not to be answered by itself, along with
 * the presses that have no end of their own.
 */
#include "ppu_context.h"
#include "ps3emu/ps3_settings.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

extern "C" uint32_t vm_read32(uint64_t addr);
extern "C" void vm_write32(uint64_t addr, uint32_t value);

namespace {

enum Kind {
    PRESS,        /* r3: is button `button` down since the last frame; the one wanted is at state + want */
    WINDOWS,      /* the same, with a list of windows */
    ONE,          /* r3: one button, asked only when it counts */
    MASH_FLAG,    /* register `out`: pressed; more of it does no harm */
    MASH_COUNT,   /* register `out`: pressed; each one counts, so at a player's pace */
    HOLD,         /* f1: how far a button or stick is held */
    TURN,         /* a stick once round: flags in the script */
    TURNING,      /* f2: how far a stick turned this frame */
};
struct Hook {
    uint32_t addr;
    uint8_t gos, kind;
    int8_t script;      /* register with the script component, or -1 for what is not one */
    int8_t state;       /* register with the step's state */
    int8_t data = -1;   /* register with the step's data */
    int8_t out = 0;     /* register the answer goes in */
    int8_t button = 0;  /* register with the button asked for */
    uint8_t want = 0;   /* PRESS, WINDOWS: where the state has the button wanted */
    uint8_t start = 0;  /* PRESS, TURN: where the data has the frame it counts from */
};
const Hook HOOKS[] = {
    { 0x00169F78, 0, PRESS, 28, 31, 30, 3, 29, 0, 8 },
    { 0x0016A420, 0, MASH_FLAG, 27, 31, 30, 29 },
    { 0x0016AA44, 0, HOLD, 31, 29, 30 },
    { 0x0016AEF0, 0, TURN, 29, 31, 30, 3, 0, 0, 4 },
    { 0x0016B8BC, 0, TURNING, 29, 31, 30 },
    { 0x001364AC, 0, MASH_FLAG, -1, 30, 29, 27 },
    { 0x00136EAC, 0, MASH_COUNT, -1, 31, -1, 3 },
    { 0x0015E4B4, 0, MASH_COUNT, -1, 25, -1, 3 },
    { 0x000F2830, 0, MASH_COUNT, -1, 30, -1, 3 },
    { 0x000F28AC, 0, MASH_COUNT, -1, 30, -1, 3 },
    { 0x000F338C, 0, MASH_COUNT, -1, 29, -1, 3 },
    { 0x000F3400, 0, MASH_COUNT, -1, 29, -1, 3 },

    { 0x0023C644, 1, PRESS, 28, 31, 30, 3, 29, 0, 8 },
    { 0x0024007C, 1, WINDOWS, 27, 31, 30, 3, 28, 4 },
    { 0x0023BDD4, 1, MASH_COUNT, 31, 29, 30, 28 },
    { 0x0023CBB8, 1, MASH_FLAG, 27, 31, 30, 29 },
    { 0x0023D2E4, 1, MASH_FLAG, 25, 31, 30, 29 },
    { 0x0023DBC8, 1, ONE, 31, 29, 30, 3 },
    { 0x0023DD1C, 1, HOLD, 31, 29, 30 },
    { 0x0023E078, 1, TURN, 29, 31, 30, 3, 0, 0, 4 },
    { 0x0023E9F0, 1, TURNING, 29, 31, 30 },
    { 0x0023ED58, 1, ONE, 28, 30, 31, 3 },
    { 0x0023EFF8, 1, ONE, 28, 30, 31, 3 },
    { 0x0023B060, 1, ONE, 26, 30, 31, 3 },
    { 0x001EA37C, 1, MASH_FLAG, -1, 30, 29, 27 },
    { 0x001EAE5C, 1, MASH_COUNT, -1, 31, -1, 3 },
    { 0x002277C4, 1, MASH_COUNT, -1, 25, -1, 3 },
};
const uint32_t GOS_MASH = 0x0023CBB8;
const uint32_t MASH_ENDLESS = 2;            /* GOS_MASH, in the data at +0x2C: it stays at its end until something else happens */
const uint32_t NOT_BY_ITSELF = 0x00040000;  /* Ghost of Sparta, in the head of a script's data at +8 */
const uint32_t FLAGS[] = { 0xA8, 0xCC };    /* of a script: */
const uint32_t OPEN = 0x00010000, DONE = 0x00060000, TURN_BEGUN = 0x00080000, TURNED = 0x00200000;
const uint32_t CLOCK[] = { 0x00654954, 0x008469FC };   /* what a frame takes, in seconds, at +0x14 */
const uint32_t SHOWN = 500;                 /* ms the picture of a button stays before it is pressed */
const float PACE = 1.0f / 15;               /* s from one press to the next */

float read_float(uint32_t a) { const uint32_t v = vm_read32(a); float f; memcpy(&f, &v, 4); return f; }

/* Whether the step is far enough: its button has been seen for a moment, or its time is about to run out. */
bool due(uint32_t now, uint32_t start, uint32_t end)
{
    return now >= start + SHOWN || now + 100 >= end;
}

/* The same for the window of a list that is open now: r29 has the list, the state which one at +0. */
bool window_due(ppu_context* ctx, uint32_t state)
{
    static uint32_t s_state, s_which, s_since;
    const uint32_t now = vm_read32((uint32_t)ctx->gpr[1] + 0x80), which = vm_read32(state), list = (uint32_t)ctx->gpr[29];
    if (state != s_state || which != s_which || now < s_since) { s_state = state; s_which = which; s_since = now; }
    if (which >= vm_read32(list + 8) >> 16) return true;
    const uint32_t shape = vm_read32(list + 4);   /* where the first one is, and how long each */
    return due(now, s_since, vm_read32(list + (shape >> 16) + which * (shape & 0xFFFF) + 0x14));
}

/* Whether a press falls on this frame. */
bool beat(const Hook& h, uint32_t state)
{
    static uint32_t s_state;
    static float s_wait;
    const uint32_t clock = vm_read32(CLOCK[h.gos]);
    s_wait -= clock ? read_float(clock + 0x14) : 1.0f / 60;
    if (state != s_state) s_wait = 0;   /* the struggles ask at two places in turn, left and right: one state, one pace */
    s_state = state;
    if (s_wait > 0) return false;
    s_wait = PACE;
    return true;
}

}  // namespace

extern "C" void origins_auto_qte(ppu_context* ctx, uint32_t addr)
{
    const char* mode = ps3_settings_str("cheats", "auto_qte", NULL, "off");
    const bool all = ps3_settings_ieq(mode, "all") != 0;
    if (!all && !ps3_settings_ieq(mode, "mash")) return;
    const Hook* h = HOOKS;
    while (h->addr != addr)
        if (++h == HOOKS + sizeof HOOKS / sizeof HOOKS[0]) return;
    const bool mash = h->kind == MASH_FLAG || h->kind == MASH_COUNT;
    if (!all && !mash) return;

    const uint32_t state = (uint32_t)ctx->gpr[h->state], sp = (uint32_t)ctx->gpr[1];
    const uint32_t script = h->script < 0 ? 0 : (uint32_t)ctx->gpr[h->script];
    static const bool log = getenv("ORIGINS_CHEAT_LOG") != NULL;
    static uint32_t s_seen, s_seen_state;
    static uint64_t s_seen_at;
    const uint64_t now_ms = log ? GetTickCount64() : 0;
    const bool fresh = s_seen != addr || s_seen_state != state || now_ms > s_seen_at + 1000;
    s_seen_at = now_ms;
    if (log && fresh) {
        s_seen = addr;
        s_seen_state = state;
        const uint32_t head = script ? vm_read32(script + 0x50) : 0;
        printf("[qte] %08X kind %d, script %08X flags %08X marks %08X, state %08X\n", addr, h->kind, script,
               script ? vm_read32(script + FLAGS[h->gos]) : 0, head ? vm_read32(head + vm_read32(head + 8) + 8) : 0, state);
    }
    if (h->gos && script) {
        const uint32_t head = vm_read32(script + 0x50);
        if (vm_read32(head + vm_read32(head + 8) + 8) & NOT_BY_ITSELF) return;
    }

    switch (h->kind) {
    case PRESS: {
        const uint32_t now = vm_read32(sp + 0x70), end = vm_read32(sp + 0x74);
        const bool right = (uint32_t)ctx->gpr[h->button] == vm_read32(state + h->want);
        const uint32_t start = vm_read32((uint32_t)ctx->gpr[h->data] + h->start) * 33;
        const bool pressed = right && ((uint32_t)ctx->gpr[h->out] || due(now, start, end));
        if (log && pressed) printf("[qte] pressed %u ms into %u\n", now - start, end - start);
        ctx->gpr[h->out] = pressed;
        break;
    }
    case WINDOWS:
        ctx->gpr[h->out] = (uint32_t)ctx->gpr[h->button] == vm_read32(state + h->want) &&
                           ((uint32_t)ctx->gpr[h->out] || window_due(ctx, state));
        break;
    case ONE:
        ctx->gpr[h->out] = 1;
        break;
    case MASH_FLAG:
        if (addr == GOS_MASH && (vm_read32((uint32_t)ctx->gpr[h->data] + 0x2C) & 3) == MASH_ENDLESS) return;
        ctx->gpr[h->out] = 1;
        break;
    case MASH_COUNT:
        ctx->gpr[h->out] = beat(*h, state);
        break;
    case HOLD:
        ctx->fpr[1] = 1;
        break;
    case TURN: {
        const uint32_t f = vm_read32(script + FLAGS[h->gos]);
        const uint32_t start = vm_read32((uint32_t)ctx->gpr[h->data] + h->start) * 33;
        if ((f & OPEN) && !(f & DONE) && due(vm_read32(sp + 0x70), start, vm_read32(sp + 0x74))) {
            ctx->gpr[h->out] = f | TURN_BEGUN | TURNED;
            vm_write32(script + FLAGS[h->gos], f | TURN_BEGUN | TURNED);
        }
        break;
    }
    case TURNING:
        ctx->fpr[2] = 10;   /* more than counts; the game takes the most it allows a frame */
        break;
    }
}

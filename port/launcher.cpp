/*
 * Origins-R -- the launcher
 *
 * What the executable shows when it is started by itself: the two games and the disc's own menu to play, the settings of
 * options.cpp (the same file as the menu in the games, which has most of them too), the keyboard's keys and the trophies.
 * It mounts the disc image again after a restart of Windows (session.cpp), starts each game as a process of its own,
 * waits hidden, and comes back when the game is closed, with a word on it if that was not the player's doing.
 *
 * In a release the games' code is not there at first: the foot of the Play page then has what it takes instead, one step
 * after the other (step_now): the disc, an RPCS3 to decrypt with, and the build (builder.cpp) with how far it is.
 *
 * The Play page is the two games' worlds side by side (launcher_art.cpp), with a chain between them that moves over to
 * make room for the one chosen. The other pages lie between a strip of each. The trophies' pictures are the disc's.
 *
 * Drawn with Direct2D, all of it on each change; draw() also notes what can be clicked and chosen (s_items). The mouse,
 * the keyboard and the controllers the games know (cellPad.c) go through the same items; what the page names as buttons
 * are those of the last one used.
 */
#include <windows.h>
#include <windowsx.h>
#undef DrawText   /* ID2D1RenderTarget has one */
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <string>
#include <vector>
#include "builder.h"
#include "i18n.h"
#include "launcher.h"
#include "launcher_art.h"
#include "options.h"
#include "session.h"
#include "textures.h"
#include "trophies.h"
#include "version.h"
#include "libs/codec/stb_image.h"
#include "libs/input/cellPad.h"
#include "ps3emu/ps3_settings.h"

enum : unsigned { C_INK = 0x0B0D10, C_BG = 0x101317, C_HOT = 0x1B2127, C_BUTTON = 0x262D34, C_LINE = 0x2A3037, C_TEXT = 0xF3E9D8,
                  C_MUTED = 0xA7A398, C_DIM = 0x6F6E68, C_EMBER = 0xFF9A3C, C_RED = 0xFF8168, C_GOOD = 0x8FD18A };
enum { P_PLAY, P_GRAPHICS, P_DISPLAY, P_CONTROLS, P_CHEATS, P_MODS, P_TROPHIES, P_SYSTEM, P_N, P_KEYS = P_N, P_ALL };
/* What an item does; its number says to what. */
enum { I_PAGE, I_GAME, I_PLAY, I_PRESET, I_OPTION, I_KEYS, I_KEY, I_KEYS_RESET, I_BACK, I_RESET, I_DISC, I_SAVES, I_LOGS, I_SET, I_TROPHY,
       I_MODS, I_MOD, I_RPCS3, I_FETCH, I_BUILD, I_STOP, I_LOG };
/* WM_PADS: the controllers' buttons held now and a PS3_PAD_KIND_*. The timer sends it; so can a test. */
enum { WM_SHOWN = WM_APP + 1, WM_ENDED, WM_DISC, WM_BUILD, WM_PADS };

static const float W = ART_W, H = ART_H, NAV = 60, FOOT = 64, STRIP = 100, X0 = STRIP + 44, X1 = W - X0;
static const float TOP = 122, ROW = 56;

struct Item { D2D1_RECT_F r; int what, n; };
static std::vector<Item> s_items;        /* of the last drawing; the page's own come first */
struct Choice { D2D1_RECT_F r; int what, n, value; };
static std::vector<Choice> s_choices;    /* the values shown side by side: a click on one is that one */
static int s_page, s_focus[P_ALL], s_own; /* s_own: how many are the page's own */
static bool s_keys_used;                 /* the chosen item is marked once the keyboard or a controller is in use */
static int s_kind;                       /* PS3_PAD_KIND_* of the last one used; NONE: the mouse */
static int s_pads, s_pads_kind;          /* the controllers there are */
static D2D1_POINT_2F s_mouse = { -1, -1 };
static HWND s_hwnd;
static float s_scale = 1;                /* pixels to a unit */
static int s_game;                       /* the game chosen, a TROPHIES_* */
static float s_at, s_from;               /* where the chain is between them, and was as it set out */
static ULONGLONG s_set_out;
static int s_disc = -1;                  /* DISC_*, -1 while it is looked for */
static int s_code = CODE_NONE;           /* CODE_*, looked at with the disc and after a build */
static bool s_programs;                  /* the decrypted programs, too */
static std::wstring s_rpcs3;             /* the one picked, or "download" */
static int s_running = -1;               /* the program started */
static bool s_up;                        /* and its window is there */
static std::wstring s_note;              /* news in the foot, bad ones in red */
static bool s_note_bad;
static int s_capture = -1;               /* the key that waits for one */
static float s_scroll;
static std::vector<Mod> s_mods;          /* as they were when the page was opened */
static int s_set;                        /* the trophy page's game */
static Trophies s_trophies[TROPHY_SETS];
static std::wstring s_saved[TROPHY_SETS]; /* when each game was last saved */
static std::wstring s_card;              /* the graphics card */

static ID2D1Factory* s_d2d;
static IDWriteFactory* s_dw;
/* Drawn into the window's DC. Direct2D's own window target presents the old way, which Windows can leave out without an
 * error: the launcher was seen as an empty white window while the firewall's question was open. */
static ID2D1DCRenderTarget* s_rt;
static ID2D1SolidColorBrush* s_br;
static float s_faint = 1;                /* all of ink() */
static IDWriteTextFormat *s_f_text, *s_f_bold, *s_f_small, *s_f_name, *s_f_page, *s_f_head, *s_f_big, *s_f_chip;
static ID2D1Bitmap* s_bm_trophy[TROPHY_SETS][PS3_TROPHY_SET_MAX];

template <class T> static void drop(T*& p) { if (p) p->Release(); p = NULL; }
static void redraw(void) { InvalidateRect(s_hwnd, NULL, FALSE); }
static D2D1_RECT_F R(float x0, float y0, float x1, float y1) { return D2D1::RectF(x0, y0, x1, y1); }
static bool in(const D2D1_RECT_F& r, D2D1_POINT_2F p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }

static std::wstring wide(const char* s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    std::wstring w((size_t)(n > 0 ? n : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, &w[0], n);
    w.resize(wcslen(w.c_str()));
    return w;
}
static std::wstring tr(const char* en) { return wide(T(en)); }

/* ---------------------------------------------------------------------------
 * Drawing
 * -----------------------------------------------------------------------*/
static ID2D1SolidColorBrush* ink(unsigned rgb, float a = 1)
{
    s_br->SetColor(D2D1::ColorF(rgb, a * s_faint));
    return s_br;
}

static void box(D2D1_RECT_F r, unsigned rgb, float rad = 0, float a = 1)
{
    if (rad > 0) s_rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), ink(rgb, a));
    else s_rt->FillRectangle(r, ink(rgb, a));
}

enum { LEFT, CENTRE, RIGHT };
static void text(const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, unsigned rgb, int how = LEFT, bool wrap = false)
{
    f->SetTextAlignment(how == LEFT ? DWRITE_TEXT_ALIGNMENT_LEADING : how == RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                                                   : DWRITE_TEXT_ALIGNMENT_CENTER);
    f->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    s_rt->DrawText(s.c_str(), (UINT32)s.size(), f, r, ink(rgb), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

static float width(const std::wstring& s, IDWriteTextFormat* f)
{
    IDWriteTextLayout* l = NULL;
    DWRITE_TEXT_METRICS m = {};
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    if (SUCCEEDED(s_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000, 100, &l))) l->GetMetrics(&m);
    drop(l);
    return ceilf(m.widthIncludingTrailingWhitespace);
}

static ID2D1Bitmap* bitmap(unsigned char* rgba, int w, int h)
{
    if (!rgba) return NULL;
    for (int i = 0; i < w * h; i++) {   /* to premultiplied BGRA */
        unsigned char* p = rgba + i * 4;
        const unsigned r = p[0], g = p[1], b = p[2], a = p[3];
        p[0] = (unsigned char)(b * a / 255);
        p[1] = (unsigned char)(g * a / 255);
        p[2] = (unsigned char)(r * a / 255);
    }
    ID2D1Bitmap* bm = NULL;
    s_rt->CreateBitmap(D2D1::SizeU((UINT32)w, (UINT32)h), rgba, (UINT32)w * 4, D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bm);
    stbi_image_free(rgba);
    return bm;
}

static ID2D1Bitmap* set_picture(const char* trp, const char* name)
{
    size_t size = 0;
    unsigned char* png = ps3_trophy_trp_file(trp, name, &size);
    if (!png) return NULL;
    int w, h, n;
    unsigned char* p = stbi_load_from_memory(png, (int)size, &w, &h, &n, 4);
    free(png);
    return bitmap(p, w, h);
}

static void trophy_pictures_release(void)
{
    for (int i = 0; i < TROPHY_SETS; i++)
        for (ID2D1Bitmap*& b : s_bm_trophy[i]) drop(b);
}

static void target_release(void)
{
    trophy_pictures_release();
    art_release();
    drop(s_br);
    drop(s_rt);
}

static bool target(void)
{
    if (s_rt) return true;
    const float dpi = 96 * s_scale;
    const D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    if (FAILED(s_d2d->CreateDCRenderTarget(&p, &s_rt))) return false;
    s_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (SUCCEEDED(s_rt->CreateSolidColorBrush(D2D1::ColorF(0), &s_br))) return true;
    target_release();
    return false;
}

/* Notes an item, and tells whether it is under the mouse or chosen with the keys. */
static bool item(D2D1_RECT_F r, int what, int n)
{
    s_items.push_back({ r, what, n });
    return s_running < 0 && (in(r, s_mouse) || (s_keys_used && (int)s_items.size() - 1 == s_focus[s_page]));
}

/* The keyboard's or controller's place, where a colour alone would not show it. */
static void mark(D2D1_RECT_F r, bool hot)
{
    if (hot && s_keys_used) s_rt->DrawRectangle(R(r.left - 4, r.top - 4, r.right + 4, r.bottom + 4), ink(C_EMBER), 2);
}

static void button(D2D1_RECT_F r, const std::wstring& s, bool hot, bool first = false)
{
    box(r, first ? (hot ? 0xFFFFFF : C_TEXT) : hot ? 0x38424B : C_BUTTON, 2);
    text(s, s_f_bold, r, first ? 0x1A100A : C_TEXT, CENTRE);
    mark(r, hot);
}

/* ---- the buttons named on the pages ---------------------------------------*/
enum { B_OK, B_BACK, B_X, B_Y, B_PREV, B_NEXT };

/* One on a round or wide ground, its middle at y; returns where it ends. */
static float chip(float x, float y, int b)
{
    static const wchar_t* const xbox[] = { L"A", L"B", L"X", L"Y", L"LB", L"RB" };
    static const wchar_t* const sony[] = { L"", L"", L"", L"", L"L1", L"R1" };
    static const wchar_t* const nintendo[] = { L"B", L"A", L"Y", L"X", L"L", L"R" };   /* by place, as the games have them */
    static const wchar_t* const keys[] = { L"Enter", L"Esc", L"", L"", L"PgUp", L"PgDn" };
    const bool pad = s_kind != PS3_PAD_KIND_KEYBOARD;
    const wchar_t* s = (s_kind == PS3_PAD_KIND_PLAYSTATION ? sony : s_kind == PS3_PAD_KIND_NINTENDO ? nintendo : pad ? xbox : keys)[b];
    const float w = pad && b < B_PREV ? 22 : width(s, s_f_chip) + 14;
    box(R(x, y - 11, x + w, y + 11), 0xFFFFFF, pad && b < B_PREV ? 11.0f : 4.0f, .18f);
    if (*s) {
        text(s, s_f_chip, R(x, y - 11, x + w, y + 11), C_TEXT, CENTRE);
    } else if (pad) {
        const float cx = x + 11, k = 5;
        if (b == B_OK) {
            s_rt->DrawLine({ cx - k, y - k }, { cx + k, y + k }, ink(C_TEXT), 1.8f);
            s_rt->DrawLine({ cx - k, y + k }, { cx + k, y - k }, ink(C_TEXT), 1.8f);
        } else if (b == B_BACK) {
            s_rt->DrawEllipse(D2D1::Ellipse({ cx, y }, k + .5f, k + .5f), ink(C_TEXT), 1.8f);
        } else if (b == B_X) {
            s_rt->DrawRectangle(R(cx - k, y - k, cx + k, y + k), ink(C_TEXT), 1.8f);
        } else {
            const D2D1_POINT_2F t[] = { { cx, y - k - 1 }, { cx + k + 1, y + k - 1 }, { cx - k - 1, y + k - 1 } };
            for (int i = 0; i < 3; i++) s_rt->DrawLine(t[i], t[(i + 1) % 3], ink(C_TEXT), 1.8f);
        }
    }
    return x + w;
}

static void draw_nav(void)
{
    static const char* const names[P_N] = { "Play", "Graphics", "Display", "Controls", "Cheats", "Mods", "Trophies", "System" };
    if (s_page == P_PLAY) for (int i = 0; i < 20; i++) box(R(0, 3.0f * (float)i, W, 3.0f * (float)(i + 1)), C_INK, 0, .8f * (1 - (float)i / 20));
    else box(R(0, 0, W, NAV), C_INK, 0, .8f);
    text(L"Origins-R", s_f_name, R(32, 0, 160, NAV), C_TEXT);
    float x = 150;
    if (s_keys_used) x = chip(x, NAV / 2 + 1, B_PREV) + 14;
    for (int i = 0; i < P_N; i++) {
        const std::wstring s = tr(names[i]);
        const float w = width(s, s_f_bold);
        const D2D1_RECT_F r = R(x - 12, 8, x + w + 12, NAV - 6);
        const bool on = i == s_page || (i == P_CONTROLS && s_page == P_KEYS), hot = in(r, s_mouse);
        s_items.push_back({ r, I_PAGE, i });
        text(s, on ? s_f_bold : s_f_text, R(x - 12, 0, x + w + 12, NAV), on || hot ? C_TEXT : 0xCFC6B7, CENTRE);
        if (on) box(R(x, 44, x + w, 46), C_TEXT);
        x += w + 26;
    }
    if (s_keys_used) chip(x - 12, NAV / 2 + 1, B_NEXT);
    text(wide(ORIGINS_VERSION), s_f_small, R(W - 180, 0, W - 32, NAV), 0xCFC6B7, RIGHT);
}

/* ---- the Play page --------------------------------------------------------*/
enum { STEP_DISC, STEP_RPCS3, STEP_BUILD, STEP_BUILDING, STEP_FAILED, STEP_NO_KIT, STEP_PLAY };
static int step_now(const Build& b)
{
    if (b.running) return STEP_BUILDING;
    if (s_disc != DISC_OK) return STEP_DISC;
    if (s_code == CODE_READY && s_programs) return STEP_PLAY;
    if (s_code == CODE_NO_KIT) return STEP_NO_KIT;
    if (!b.error.empty()) return STEP_FAILED;
    return s_programs ? STEP_BUILD : STEP_RPCS3;
}

static const float FOOT_STEP = 124;

/* The foot while something is still to be done, with one or two buttons. */
static void draw_step(int step, const Build& b)
{
    const float y0 = H - FOOT_STEP, x0 = 48, x1 = W - 32;
    const D2D1_RECT_F b1 = R(x1 - 220, y0 + 18, x1, y0 + 58), b2 = R(x1 - 220, y0 + 66, x1, y0 + 106), one = R(x1 - 220, y0 + 40, x1, y0 + 84);
    const D2D1_RECT_F t = R(x0, y0 + 24, b1.left - 40, H - 10);
    if (step == STEP_DISC) {
        static const char* const why[] = { "", "Choose your disc image (.iso) of God of War: Origins Collection, or its folder.",
            "The disc image is no longer where it was. Choose it again.", "Windows could not mount the disc image.",
            "This is another game. The port plays God of War: Origins Collection, BCUS98289.",
            "The game's files could not be linked into the vfs folder." };
        text(tr(s_disc < 0 ? "Looking for the disc..." : why[s_disc]), s_f_text, R(t.left, y0, t.right, H), s_disc > DISC_NONE ? C_RED : C_TEXT);
        if (s_disc > DISC_OK) button(one, tr("Choose..."), item(one, I_DISC, 0), true);
    } else if (step == STEP_NO_KIT) {
        text(tr("The games' code is not built, and the kit folder is not beside the program: unpack the whole download again."), s_f_text, t,
             C_RED, LEFT, true);
    } else if (step == STEP_RPCS3) {
        text(tr("RPCS3 is needed once, to decrypt the games' programs. Choose the one you have, or let the launcher download the "
                "official build (it is removed afterwards). Then the games' code is built on this PC, in about 10 minutes."), s_f_text, t,
             C_TEXT, LEFT, true);
        button(b1, tr("Choose rpcs3.exe..."), item(b1, I_RPCS3, 0), true);
        button(b2, tr("Download RPCS3"), item(b2, I_FETCH, 0));
    } else if (step == STEP_BUILD) {
        text(tr(s_code == CODE_OLD ? "The games' code is from another version. It has to be built again, in about 10 minutes."
                                   : "The games' code is built on this PC from your disc, once: about 10 minutes."), s_f_text,
             R(t.left, y0, t.right, H), C_TEXT);
        button(one, tr("Build"), item(one, I_BUILD, 0), true);
    } else if (step == STEP_FAILED) {
        text(tr("Not built:") + L" " + tr(b.error.c_str()), s_f_text, t, C_RED, LEFT, true);
        button(b1, tr("Try again"), item(b1, I_BUILD, 0), true);
        if (s_programs) button(b2, tr("Log"), item(b2, I_LOG, 0));
        else button(b2, tr("Choose rpcs3.exe..."), item(b2, I_RPCS3, 0));
    } else {
        std::wstring s = b.what.empty() ? tr("Starting...") : tr(b.what.c_str());
        wchar_t m[64] = L"";
        if (b.left >= 90) swprintf(m, 64, tr("about %d min left").c_str(), (b.left + 30) / 60);
        else if (b.left >= 0) swprintf(m, 64, L"%ls", tr("about a minute left").c_str());
        text(s, s_f_bold, R(t.left, y0 + 20, t.right, y0 + 44), C_TEXT);
        text(m, s_f_text, R(t.left, y0 + 20, t.right, y0 + 44), C_MUTED, RIGHT);
        box(R(t.left, y0 + 54, t.right, y0 + 60), C_LINE);
        box(R(t.left, y0 + 54, t.left + (t.right - t.left) * (float)b.permille / 1000, y0 + 60), C_EMBER);
        text(tr("You can use the PC meanwhile. Stopped or closed, it goes on from there the next time."), s_f_small,
             R(t.left, y0 + 72, t.right, y0 + 106), C_MUTED, LEFT, true);
        button(one, tr("Stop"), item(one, I_STOP, 0));
    }
}

/* The picture settings a preset stands for. */
static const char* const k_preset_keys[] = { "render_scale", "shadow_resolution", "scaling", "antialiasing", "anisotropy" };
struct Preset { const char* name; const char* v[5]; };
static const Preset k_presets[] = { { "Light", { "1", "1", "bilinear", "off", "game" } },
                                    { "Balanced", { "1.3333", "2", "fsr1", "smaa", "16" } },
                                    { "Ultra", { "2", "4", "fsr1", "smaa", "16" } } };

static const Option* option_of(const char* section, const char* key)
{
    for (int i = 0; i < origins_option_count(); i++)
        if (!strcmp(origins_option(i)->section, section) && !strcmp(origins_option(i)->key, key)) return origins_option(i);
    return NULL;
}

/* The one the settings are now, -1 for another mixture. */
static int preset_now(void)
{
    for (int p = 0; p < 3; p++) {
        bool same = true;
        for (int i = 0; i < 5; i++) {
            const Option* o = option_of("graphics", k_preset_keys[i]);
            const int v = o ? origins_option_value(*o) : -1;
            same = same && v >= 0 && !strcmp(o->values[v], k_presets[p].v[i]);
        }
        if (same) return p;
    }
    return -1;
}

static void preset_set(int p)
{
    for (int i = 0; i < 5; i++) ps3_settings_change("graphics", k_preset_keys[i], k_presets[p].v[i]);
}

static std::wstring pads_name(void)
{
    return tr(!s_pads ? "Keyboard and mouse" : s_pads_kind == PS3_PAD_KIND_PLAYSTATION ? "PlayStation controller"
              : s_pads_kind == PS3_PAD_KIND_NINTENDO ? "Nintendo controller" : "Xbox controller");
}

/* The foot once all is ready: what will be played with, the presets, the disc's menu. */
static void draw_ready(bool can)
{
    const float y = H - FOOT;
    float x = W - 32;
    struct Word { std::wstring s; int what, n; bool on; };
    const int now = preset_now();
    std::vector<Word> words;
    for (int i = 0; i < 3; i++) words.push_back({ tr(k_presets[i].name), I_PRESET, i, i == now });
    if (now < 0) words.push_back({ tr("Custom"), -1, 0, true });
    const std::wstring menu = tr("Disc menu"), head = tr("Picture");
    const float wm = width(menu, s_f_bold);
    const D2D1_RECT_F m = R(x - wm - 28, y + 13, x, H - 13);
    x = m.left - 34;
    for (const Word& w : words) x -= width(w.s, s_f_bold) + 22;
    x += 22;
    const float x0 = x;
    for (const Word& w : words) {
        const float ww = width(w.s, s_f_bold);
        const D2D1_RECT_F r = R(x - 8, y + 14, x + ww + 8, H - 14);
        const bool hot = w.what >= 0 && item(r, w.what, w.n);
        text(w.s, w.on ? s_f_bold : s_f_text, R(x - 8, y, x + ww + 8, H), w.on || hot ? C_TEXT : C_MUTED, CENTRE);
        if (w.on) box(R(x, y + 45, x + ww, y + 47), C_EMBER);
        mark(R(r.left + 2, r.top + 2, r.right - 2, r.bottom - 2), hot);
        x += ww + 22;
    }
    const float hw = width(head, s_f_text);
    text(head, s_f_text, R(x0 - hw - 22, y, x0 - 18, H), C_MUTED);
    float left = x0 - hw - 22;
    if (s_keys_used && s_kind != PS3_PAD_KIND_KEYBOARD) chip(left -= 32, y + 32, B_Y);
    if (can) button(m, menu, item(m, I_PLAY, 0));
    else button(m, menu, false);

    if (!s_note.empty()) {
        text(s_note, s_f_small, R(48, y + (width(s_note, s_f_small) > left - 72 ? 14 : 23), left - 24, H - 8), s_note_bad ? C_RED : C_TEXT, LEFT, true);
        return;
    }
    s_rt->FillEllipse(D2D1::Ellipse({ 52, y + 32 }, 4, 4), ink(C_GOOD));
    const std::wstring ready = tr("Ready to play");
    const float rw = width(ready, s_f_text);
    text(ready, s_f_text, R(66, y, 70 + rw, H), C_TEXT);
    x = 66 + rw + 24;
    if (!s_card.empty()) {
        text(s_card, s_f_text, R(x, y, left - 20, H), C_MUTED);
        x += width(s_card, s_f_text) + 24;
    }
    text(pads_name(), s_f_text, R(x, y, left - 20, H), C_MUTED);
}

static void draw_game(int g, float sel, float base, int step)
{
    static const wchar_t* const names[] = { L"Chains\nof Olympus", L"Ghost\nof Sparta" };
    const bool can = step == STEP_PLAY && s_running < 0;
    const float x = g ? 742 - 252 * sel : 48;
    float y = base;
    if (step == STEP_PLAY) {
        const std::wstring s = s_running == g + 1 ? tr(s_up ? "Running" : "Starting...") : tr("Play");
        const D2D1_RECT_F r = R(x, base - 50, x + (width(s, s_f_big) > 70 ? width(s, s_f_big) + 88 : 176), base);
        if (g == s_game) {
            const bool hot = can && item(r, I_PLAY, g + 1);
            s_faint = sel;
            box(r, hot ? 0xFFFFFF : C_TEXT, 2, can ? 1 : .6f);
            text(s, s_f_big, r, 0x1A100A, CENTRE);
            mark(r, hot);
            if (can && s_keys_used) chip(r.right + 16, base - 25, B_OK);
            s_faint = 1;
        }
        y -= 72 * sel;
    }
    const Trophies& t = s_trophies[g];
    const std::wstring h1 = tr("Last save"), v1 = s_saved[g].empty() ? tr("None yet") : s_saved[g];
    text(h1, s_f_small, R(x, y - 40, x + 200, y - 22), 0xC3B8A6);
    text(v1, s_f_text, R(x, y - 22, x + 200, y), C_TEXT);
    if (t.set.count) {
        wchar_t b[64];
        const float x2 = x + fmaxf(width(h1, s_f_small), width(v1, s_f_text)) + 28;
        swprintf(b, 64, tr("%d of %d").c_str(), t.won_n, t.set.count);
        text(tr("Trophies"), s_f_small, R(x2, y - 40, x2 + 160, y - 22), 0xC3B8A6);
        text(b, s_f_text, R(x2, y - 22, x2 + 160, y), C_TEXT);
    }
    const float k = .6f + .4f * sel;
    s_rt->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(x, y - 54 - 134 * k));
    text(names[g], s_f_head, R(-2, 0, 600, 200), C_TEXT, LEFT, true);
    s_rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

static void draw_play(void)
{
    const Build b = builder_state();
    const int step = step_now(b);
    static int was = STEP_PLAY;
    if (step != was) s_focus[P_PLAY] = 0;   /* on what the new step is for, or on Play */
    was = step;
    const float foot = step == STEP_PLAY ? FOOT : FOOT_STEP;
    art_worlds(s_at);
    draw_game(0, 1 - s_at, H - foot - 40, step);
    draw_game(1, s_at, H - foot - 40, step);
    box(R(0, H - foot, W, H), C_INK);
    if (step == STEP_PLAY) draw_ready(s_running < 0);
    else draw_step(step, b);
}

/* ---- the other pages ------------------------------------------------------*/
static void title(const std::wstring& s, const char* sub = NULL)
{
    text(s, s_f_page, R(X0, 66, X1, 114), C_TEXT);
    if (sub) text(tr(sub), s_f_small, R(X0 + width(s, s_f_page) + 20, 74, X1 - 180, 114), C_MUTED);
}

/* A row's ground, label and description; right: how much of it is its control's. */
static bool row(float y, int what, int n, const std::wstring& label, const std::wstring& desc, float right)
{
    const D2D1_RECT_F r = R(X0 - 20, y, X1 + 20, y + ROW);
    const bool hot = item(r, what, n);
    box(R(X0, y, X1, y + 1), C_LINE);
    if (hot) {
        box(r, C_HOT);
        box(R(r.left, y, r.left + 3, y + ROW), C_EMBER);
    }
    const D2D1_RECT_F d = R(X0, y + 25, X1 - right - 28, y + ROW - 1);
    const bool two = width(desc, s_f_small) > d.right - d.left;
    text(label, s_f_bold, R(X0, y + (two ? 3 : 8), d.right, y + (two ? 24 : 30)), C_TEXT);
    text(desc, s_f_small, two ? R(d.left, y + 23, d.right, d.bottom) : R(d.left, y + 29, d.right, d.bottom), C_MUTED, LEFT, true);
    return hot;
}

/* Values side by side with the one that is set underlined, from the right; how wide they are. */
static const float GAP = 22;
static float words_width(const std::vector<std::wstring>& w)
{
    float x = 0;
    for (const std::wstring& s : w) x += width(s, s_f_bold) + GAP;
    return x - GAP;
}

static void words(float x, float y, float h, const std::vector<std::wstring>& w, int now, int what, int n)
{
    for (size_t i = 0; i < w.size(); i++) {
        const float ww = width(w[i], s_f_bold);
        const D2D1_RECT_F r = R(x - GAP / 2, y, x + ww + GAP / 2, y + h);
        const bool on = (int)i == now;
        s_choices.push_back({ r, what, n, (int)i });
        text(w[i], on ? s_f_bold : s_f_text, r, on || in(r, s_mouse) ? C_TEXT : C_MUTED, CENTRE);
        if (on) box(R(x, y + h / 2 + 13, x + ww, y + h / 2 + 15), C_EMBER);
        x += ww + GAP;
    }
}

static float draw_options(int tab, float y)
{
    static const float STEPPER = 270;
    for (int i = 0; i < origins_option_count(); i++) {
        const Option& o = *origins_option(i);
        if (o.tab != tab || !origins_option_applies(o)) continue;
        const int v = origins_option_value(o);
        std::vector<std::wstring> w;
        for (int k = 0; k < o.n; k++) w.push_back(tr(origins_option_name(o, k)));
        const float all = words_width(w);
        if (all <= 430 && v >= 0) {
            row(y, I_OPTION, i, tr(o.label), tr(o.desc), all);
            words(X1 - all, y, ROW, w, v, I_OPTION, i);
        } else {   /* too many to show, or a value of the player's own: arrows; a click left of the middle goes back */
            const bool hot = row(y, I_OPTION, i, tr(o.label), tr(o.desc), STEPPER);
            const float l = X1 - STEPPER;
            text(L"\u2039", s_f_big, R(l, y - 3, l + 24, y + ROW - 3), v > 0 ? (hot ? C_EMBER : C_MUTED) : C_LINE, CENTRE);
            text(L"\u203A", s_f_big, R(X1 - 24, y - 3, X1, y + ROW - 3), v + 1 < o.n ? (hot ? C_EMBER : C_MUTED) : C_LINE, CENTRE);
            text(v < 0 ? wide(ps3_settings_str(o.section, o.key, NULL, o.def)) : w[(size_t)v], s_f_bold, R(l + 24, y, X1 - 24, y + ROW), C_TEXT, CENTRE);
            if (v > 0) s_choices.push_back({ R(l - 10, y, l + STEPPER / 3, y + ROW), I_OPTION, i, v - 1 });
        }
        y += ROW;
    }
    return y;
}

static float draw_link(float y, int what, const char* label, const std::wstring& desc, const char* name)
{
    const std::wstring s = tr(name);
    const float w = fmaxf(width(s, s_f_bold) + 36, 110);
    const bool hot = row(y, what, 0, tr(label), desc, w);
    box(R(X1 - w, y + 11, X1, y + 45), hot ? 0x38424B : C_BUTTON, 2);
    text(s, s_f_bold, R(X1 - w, y + 11, X1, y + 45), C_TEXT, CENTRE);
    return y + ROW;
}

static int page_tab(void)
{
    return s_page == P_GRAPHICS ? OPT_GRAPHICS : s_page == P_DISPLAY ? OPT_DISPLAY : s_page == P_CONTROLS ? OPT_CONTROLS
         : s_page == P_CHEATS ? OPT_CHEATS : s_page == P_MODS ? OPT_MODS : OPT_SYSTEM;
}

static void draw_mods(float y)
{
    y = draw_link(y, I_MODS, "Mods folder", tr("A folder here for each mod. docs/MODS.md tells how to make one, or an HD pack from your disc."), "Open");
    const size_t most = (size_t)((H - 36 - y) / ROW);
    const std::vector<std::wstring> onoff = { tr("Off"), tr("On") };
    for (size_t i = 0; i < s_mods.size(); i++) {
        const Mod& m = s_mods[i];
        wchar_t b[128];
        if (i + 1 == most && s_mods.size() > most) {   /* no room for the rest: they are on or off as they were */
            swprintf(b, 64, L"+ %d", (int)(s_mods.size() - i));
            text(b, s_f_text, R(X0, y, X1, y + 40), C_MUTED);
            return;
        }
        swprintf(b, 128, tr("%d pictures, %d MB").c_str(), m.pictures, (int)((m.bytes + 0xFFFFF) >> 20));
        row(y, I_MOD, (int)i, m.name, b, words_width(onoff));
        words(X1 - words_width(onoff), y, ROW, onoff, m.on, I_MOD, (int)i);
        y += ROW;
    }
    if (s_mods.empty()) text(tr("No mods yet."), s_f_text, R(X0, y + 10, X1, y + 40), C_MUTED);
}

static void defaults_button(int what)
{
    const std::wstring s = tr("Defaults");
    const D2D1_RECT_F r = R(X1 - width(s, s_f_bold) - 32, 74, X1, 108);
    button(r, s, item(r, what, 0));
}

static void draw_settings(void)
{
    static const char* const names[P_N] = { "", "Graphics", "Display", "Controls", "Cheats", "Mods", "", "System" };
    title(tr(names[s_page]));
    float y = TOP;
    if (s_page == P_CONTROLS) y = draw_link(y, I_KEYS, "Keyboard", tr("Which key is which button."), "Keys...");
    y = draw_options(page_tab(), y);
    if (s_page == P_SYSTEM) {
        y = draw_options(OPT_LAUNCHER, y);
        const wchar_t* p = session_disc_path();
        y = draw_link(y, I_DISC, "Disc", *p ? p : s_disc == DISC_OK ? tr("Found in the vfs folder.") : tr("None chosen yet."), "Choose...");
        y = draw_link(y, I_SAVES, "Saves", tr("The folder with the saves of both games."), "Open");
        y = draw_link(y, I_LOGS, "Logs", tr("What each session wrote down, for when something goes wrong."), "Open");
    }
    if (s_page == P_MODS) draw_mods(y);
    else box(R(X0, y, X1, y + 1), C_LINE);
    defaults_button(I_RESET);
}

static void draw_keys(void)
{
    title(tr("Keyboard"), s_capture >= 0 ? "Press a key or a mouse button. Esc leaves it, Delete clears it."
                                         : "Choose a line, then press its new key.");
    const float cw = (X1 - X0 - 40) / 2, h = 41;
    const int half = origins_key_count() / 2;
    for (int i = 0; i < origins_key_count(); i++) {
        const Key& k = *origins_key(i);
        const float x = X0 + (cw + 40) * (float)(i / half), y = TOP + h * (float)(i % half);
        const D2D1_RECT_F r = R(x - 12, y, x + cw + 12, y + h);
        const bool wait = s_capture == i, hot = item(r, I_KEY, i) || wait;
        box(R(x, y, x + cw, y + 1), C_LINE);
        if (hot) {
            box(r, C_HOT);
            box(R(r.left, y, r.left + 3, y + h), C_EMBER);
        }
        text(tr(k.label), s_f_text, R(x, y, x + cw, y + h), C_TEXT);
        text(wait ? tr("Press a key...") : wide(ps3_settings_str("keyboard", k.key, NULL, k.def)), s_f_bold, R(x, y, x + cw, y + h),
             wait ? C_EMBER : C_MUTED, RIGHT);
    }
    const D2D1_RECT_F b = R(X0, H - 88, X0 + 130, H - 52);
    button(b, tr("Back"), item(b, I_BACK, 0));
    defaults_button(I_KEYS_RESET);
}

static const float TROW = 64, TEND = H - 34;

static void draw_trophies(void)
{
    title(tr("Trophies"));
    const Trophies& t = s_trophies[s_set];
    std::vector<std::wstring> w;
    for (int i = 0; i < TROPHY_SETS; i++) {
        wchar_t b[96];
        swprintf(b, 96, L"%ls  %d/%d", i == TROPHIES_GOS ? L"Ghost of Sparta" : L"Chains of Olympus", s_trophies[i].won_n, s_trophies[i].set.count);
        w.push_back(b);
    }
    const D2D1_RECT_F g = R(X1 - words_width(w), 72, X1, 110);
    mark(R(g.left - 6, g.top + 2, g.right + 6, g.bottom), item(g, I_SET, 0) && s_keys_used);
    words(g.left, g.top, g.bottom - g.top, w, s_set, I_SET, 0);
    if (!t.set.count) {
        text(tr("The game's trophy list could not be read."), s_f_text, R(X0, TOP, X1, TOP + 40), C_MUTED);
        return;
    }
    const float seen_h = TEND - TOP, most = TROW * (float)t.set.count - seen_h;
    if (s_keys_used && s_focus[P_TROPHIES] > 0) {   /* the chosen one in view */
        const float y = TROW * (float)(s_focus[P_TROPHIES] - 1);
        if (s_scroll > y) s_scroll = y;
        if (s_scroll < y + TROW - seen_h) s_scroll = y + TROW - seen_h;
    }
    if (s_scroll > most) s_scroll = most;
    if (s_scroll < 0) s_scroll = 0;
    static const char* const grades[] = { "", "Platinum", "Gold", "Silver", "Bronze" };
    static const unsigned colours[] = { C_TEXT, 0xB9D3E8, 0xFFCC6A, 0xC9CDD4, 0xD08A5A };
    s_rt->PushAxisAlignedClip(R(STRIP, TOP, W - STRIP, TEND), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < t.set.count; i++) {
        const float y = TOP + TROW * (float)i - s_scroll;
        const D2D1_RECT_F r = R(X0 - 20, y, X1 + 20, y + TROW);
        D2D1_RECT_F seen = r;
        if (seen.top < TOP) seen.top = TOP;
        if (seen.bottom > TEND) seen.bottom = TEND;
        const bool on = item(seen, I_TROPHY, i);
        if (y > TEND || y + TROW < TOP) continue;
        const PS3TrophyEntry& e = t.set.t[i];
        const bool won = t.won[i], hidden = e.hidden && !won;
        const int grade = e.grade >= 1 && e.grade <= 4 ? e.grade : 0;
        box(R(X0, y, X1, y + 1), C_LINE);
        if (on) {
            box(r, C_HOT);
            box(R(r.left, y, r.left + 3, y + TROW), C_EMBER);
        }
        if (!hidden) {
            char name[16];
            snprintf(name, sizeof name, "TROP%03d.PNG", i);
            if (!s_bm_trophy[s_set][i]) s_bm_trophy[s_set][i] = set_picture(t.set.path, name);
            if (s_bm_trophy[s_set][i]) s_rt->DrawBitmap(s_bm_trophy[s_set][i], R(X0, y + 8, X0 + 48, y + 56), won ? 1 : 0.35f);
        } else {
            text(L"?", s_f_big, R(X0, y, X0 + 48, y + TROW), C_DIM, CENTRE);
        }
        text(hidden ? tr("Hidden trophy") : wide(e.name), s_f_bold, R(X0 + 66, y + 9, X1 - 170, y + 32), won ? C_TEXT : C_MUTED);
        text(hidden ? tr("What it takes is shown once it is earned.") : wide(e.detail), s_f_small, R(X0 + 66, y + 32, X1 - 170, y + 54),
             won ? C_MUTED : C_DIM);
        text(tr(grades[grade]), s_f_bold, R(X1 - 165, y + 9, X1, y + 32), won ? colours[grade] : C_DIM, RIGHT);
        const time_t when = (time_t)t.when[i];
        struct tm tm;
        if (won && when && !localtime_s(&tm, &when)) {
            wchar_t d[32];
            wcsftime(d, 32, L"%Y-%m-%d %H:%M", &tm);
            text(d, s_f_small, R(X1 - 165, y + 32, X1, y + 54), C_MUTED, RIGHT);
        }
    }
    s_rt->PopAxisAlignedClip();
}

/* What the buttons do on these pages, for whoever uses them. */
static void draw_hints(void)
{
    if (!s_keys_used || s_capture >= 0) return;
    const float y = H - 17;
    float x = X0;
    const struct { int b; const char* s; } h[] = { { B_OK, "Choose" }, { B_BACK, "Back" }, { B_X, "Defaults" } };
    const int n = s_page == P_TROPHIES || s_kind == PS3_PAD_KIND_KEYBOARD ? 2 : 3;
    for (int i = 0; i < n; i++) {
        const std::wstring s = tr(h[i].s);
        x = chip(x, y, h[i].b) + 8;
        text(s, s_f_small, R(x, y - 12, X1, y + 12), C_MUTED);
        x += width(s, s_f_small) + 24;
    }
}

static void draw(HDC dc)
{
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    if (!target() || FAILED(s_rt->BindDC(dc, &rc))) return;
    static ID2D1DCRenderTarget* made;   /* the target the worlds are for */
    if (made != s_rt || !art_ready()) {
        if (!art_make(s_d2d, s_rt)) { target_release(); return; }
        made = s_rt;
    }
    s_items.clear();
    s_choices.clear();
    s_rt->BeginDraw();
    s_rt->Clear(D2D1::ColorF(C_BG));
    if (s_page == P_PLAY) {
        draw_play();
    } else {
        art_strip(0, R(0, 0, STRIP, H));
        art_strip(1, R(W - STRIP, 0, W, H));
        if (s_page == P_TROPHIES) draw_trophies();
        else if (s_page == P_KEYS) draw_keys();
        else draw_settings();
        draw_hints();
    }
    s_own = (int)s_items.size();
    draw_nav();
    if (s_page == P_PLAY) {   /* last: what lies on them comes first */
        const float x = art_seam(s_at, H / 2);
        s_items.push_back({ s_game ? R(0, NAV, x, H - FOOT) : R(x, NAV, W, H - FOOT), I_GAME, !s_game });
    }
    if (s_rt->EndDraw() == D2DERR_RECREATE_TARGET) {
        target_release();
        redraw();
    }
}

/* ---------------------------------------------------------------------------
 * What the items do
 * -----------------------------------------------------------------------*/
static void keep(void)
{
    if (ps3_settings_keep() == 0) return;
    s_note = tr("The settings file could not be written.");
    s_note_bad = true;
}

/* When a game was last saved, as Windows writes a day and a time: the newest file in its slots' folders. */
static std::wstring saved_when(const wchar_t* slots)
{
    const std::wstring dir = wide(getenv("PS3_HDD0_ROOT")) + L"/home/00000001/savedata/";
    FILETIME best = {}, local;
    WIN32_FIND_DATAW d, f;
    HANDLE h = FindFirstFileW((dir + slots).c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return L"";
    do {
        HANDLE k = FindFirstFileW((dir + d.cFileName + L"/*").c_str(), &f);
        if (k == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && CompareFileTime(&f.ftLastWriteTime, &best) > 0) best = f.ftLastWriteTime;
        } while (FindNextFileW(k, &f));
        FindClose(k);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    SYSTEMTIME t;
    if (!best.dwHighDateTime || !FileTimeToLocalFileTime(&best, &local) || !FileTimeToSystemTime(&local, &t)) return L"";
    const wchar_t* locale = !strcmp(i18n_code(), "id") ? L"id-ID" : L"en-US";
    wchar_t day[32] = L"", hour[32] = L"";
    GetDateFormatEx(locale, 0, &t, L"d MMM", day, 32, NULL);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, NULL, hour, 32);
    return std::wstring(day) + L", " + hour;
}

/* What the Play and Trophies pages say of the games: again after each one. */
static void progress_read(void)
{
    if (s_disc == DISC_OK)
        for (int i = 0; i < TROPHY_SETS; i++) origins_trophies_read(i, &s_trophies[i]);
    s_saved[TROPHIES_COO] = saved_when(L"BCUS98289-COO*");
    s_saved[TROPHIES_GOS] = saved_when(L"BCUS98289-GOS*");
}

static void page(int p)
{
    s_page = p;
    s_capture = -1;
    if (p == P_TROPHIES) s_scroll = 0;
    if (p == P_MODS) s_mods = origins_mods();
    if (p == P_PLAY) s_focus[p] = 0;
}

/* The chain moves over to the other game, at once if Windows is told to leave out such things. */
static void choose_game(int g)
{
    if (g == s_game || s_running >= 0) return;
    s_game = g;
    BOOL moves = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
    s_from = moves ? s_at : (float)g;
    s_set_out = GetTickCount64();
    redraw();
}

static void move_chain(void)
{
    if (s_at == (float)s_game) return;
    const float t = fminf((float)(GetTickCount64() - s_set_out) / 260, 1), k = 1 - (1 - t) * (1 - t) * (1 - t);
    s_at = t >= 1 ? (float)s_game : s_from + ((float)s_game - s_from) * k;
    redraw();
}

static void set_option(const Option& o, int i)
{
    if (i == origins_option_value(o)) return;
    ps3_settings_change(o.section, o.key, o.values[i]);
    if (!strcmp(o.key, "menu_language")) {
        i18n_set(o.values[i]);
        progress_read();
    }
    keep();
}

static void step(const Option& o, int by, bool round)
{
    const int was = origins_option_value(o);
    int i = was < 0 ? 0 : was + by;
    if (i < 0) i = round ? o.n - 1 : 0;
    if (i >= o.n) i = round ? 0 : o.n - 1;
    set_option(o, i);
}

static void on_build(void) { PostMessageW(s_hwnd, WM_BUILD, 0, 0); }
static void look_code(void)
{
    s_code = builder_code();
    s_programs = session_programs_ready() != 0;
}

static void on_shown(void) { PostMessageW(s_hwnd, WM_SHOWN, 0, 0); }

struct Start { int program, x, y; };
static DWORD WINAPI game_thread(LPVOID p)
{
    const Start s = *(Start*)p;
    delete (Start*)p;
    const long long code = session_play(s.program, s.x, s.y, on_shown);
    PostMessageW(s_hwnd, WM_ENDED, 0, (LPARAM)code);
    return 0;
}

static void play(int program)
{
    if (s_running >= 0) return;
    RECT r;
    GetWindowRect(s_hwnd, &r);
    if (program) {
        ps3_settings_change("launcher", "game", origins_program_name(program));
        keep();
    }
    s_running = program;
    s_up = false;
    s_note = program ? L"" : tr("Starting...");
    s_note_bad = false;
    ps3_pad_controllers_close();   /* the game's now */
    HANDLE h = CreateThread(NULL, 0, game_thread, new Start{ program, (r.left + r.right) / 2, (r.top + r.bottom) / 2 }, 0, NULL);
    if (h) CloseHandle(h);
    else s_running = -1;
}

static void ended(long long code)
{
    s_running = -1;
    if (code == 0 && !strcmp(ps3_settings_str("launcher", "after", NULL, "return"), "close")) {
        DestroyWindow(s_hwnd);
        return;
    }
    s_note = L"";
    s_note_bad = code != 0;
    if (code == -1) {
        s_note = tr("The game could not be started.");
    } else if (code) {
        wchar_t b[32];
        swprintf(b, 32, L" (0x%llX)", code);
        s_note = tr("The game ended unexpectedly. The newest log says more: System, Logs.") + b;
    }
    char path[1100];   /* the game's own menu may have changed them */
    snprintf(path, sizeof path, "%s", ps3_settings_path());
    ps3_settings_load(path);
    i18n_set(ps3_settings_str("system", "menu_language", "ORIGINS_LANG", "auto"));
    progress_read();
    ShowWindow(s_hwnd, SW_SHOW);
    SetForegroundWindow(s_hwnd);
}

struct Find { std::wstring path; };
static DWORD WINAPI disc_thread(LPVOID p)
{
    Find* f = (Find*)p;
    const int r = f->path.empty() ? session_disc() : session_disc_use(f->path.c_str());
    delete f;
    PostMessageW(s_hwnd, WM_DISC, 0, r);
    return 0;
}

static void find_disc(const std::wstring& picked)
{
    s_disc = -1;
    HANDLE h = CreateThread(NULL, 0, disc_thread, new Find{ picked }, 0, NULL);
    if (h) CloseHandle(h);
}

/* The file the player picks, "" for none. */
static std::wstring choose_file(const std::wstring& head, const std::wstring& name, const wchar_t* pattern)
{
    IFileOpenDialog* d = NULL;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return L"";
    const COMDLG_FILTERSPEC spec[] = { { name.c_str(), pattern } };
    d->SetFileTypes(1, spec);
    d->SetTitle(head.c_str());
    IShellItem* it = NULL;
    PWSTR p = NULL;
    std::wstring path;
    if (SUCCEEDED(d->Show(s_hwnd)) && SUCCEEDED(d->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) path = p;
    if (p) CoTaskMemFree(p);
    drop(it);
    drop(d);
    return path;
}

static void choose_disc(void)
{
    if (s_running >= 0 || s_disc == -1 || builder_state().running) return;
    std::wstring path = choose_file(tr("The disc image, or PS3_DISC.SFB in the game's folder"), tr("Disc image"), L"*.iso;PS3_DISC.SFB");
    const size_t slash = path.find_last_of(L'\\');
    if (slash != std::wstring::npos && !_wcsicmp(path.c_str() + slash + 1, L"PS3_DISC.SFB")) path.resize(slash);
    if (!path.empty()) find_disc(path);
}

static void build(const std::wstring& rpcs3)
{
    if (s_disc != DISC_OK || s_running >= 0) return;
    s_rpcs3 = rpcs3;
    builder_start(s_programs ? L"" : rpcs3, on_build);
}

static void open_folder(const std::wstring& dir)
{
    std::wstring d = dir;
    for (wchar_t& c : d) if (c == L'/') c = L'\\';
    ShellExecuteW(s_hwnd, L"open", d.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

static void switch_mod(int i, bool on)
{
    s_mods[(size_t)i].on = on;
    origins_mod_switch(s_mods[(size_t)i].name, on);
    keep();
}

static void set_key(const char* name)
{
    ps3_settings_change("keyboard", origins_key(s_capture)->key, name);
    s_capture = -1;
    keep();
}

/* by: -1 or 1 for left and right on it, 0 for a click or Enter. */
static void act(const Item& it, int by)
{
    if (by && it.what != I_OPTION && it.what != I_SET && it.what != I_MOD) return;
    switch (it.what) {
    case I_PAGE: page(it.n); break;
    case I_GAME: choose_game(it.n); break;
    case I_PRESET:
        preset_set(it.n);
        keep();
        break;
    case I_PLAY: play(it.n); break;
    case I_OPTION: step(*origins_option(it.n), by ? by : 1, !by); break;
    case I_KEYS: page(P_KEYS); break;
    case I_KEY: s_capture = it.n; break;
    case I_KEYS_RESET:
        for (int i = 0; i < origins_key_count(); i++) ps3_settings_change("keyboard", origins_key(i)->key, origins_key(i)->def);
        keep();
        break;
    case I_BACK: page(P_CONTROLS); break;
    case I_RESET: {
        const int tab = page_tab();
        for (int i = 0; i < origins_option_count(); i++) {
            const Option& o = *origins_option(i);
            if (o.tab == tab || (tab == OPT_SYSTEM && o.tab == OPT_LAUNCHER)) ps3_settings_change(o.section, o.key, o.def);
        }
        if (s_page == P_MODS) {
            ps3_settings_change("mods", "off", "");
            s_mods = origins_mods();
        }
        i18n_set(ps3_settings_str("system", "menu_language", NULL, "auto"));
        progress_read();
        keep();
        break;
    }
    case I_DISC: choose_disc(); break;
    case I_RPCS3: {
        const std::wstring p = choose_file(tr("Your RPCS3"), L"rpcs3.exe", L"rpcs3.exe");
        if (!p.empty()) build(p);
        break;
    }
    case I_FETCH: build(L"download"); break;
    case I_BUILD: build(s_rpcs3); break;
    case I_STOP: builder_stop(); break;
    case I_LOG: open_folder(builder_log()); break;
    case I_SAVES: open_folder(wide(getenv("PS3_HDD0_ROOT")) + L"\\home\\00000001\\savedata"); break;
    case I_MODS:
        CreateDirectoryW(origins_mods_folder().c_str(), NULL);
        open_folder(origins_mods_folder());
        break;
    case I_MOD: switch_mod(it.n, by ? by > 0 : !s_mods[(size_t)it.n].on); break;
    case I_LOGS: open_folder(std::wstring(session_home()) + L"\\logs"); break;
    case I_SET:
        if (by ? s_set + by >= 0 && s_set + by < TROPHY_SETS : 1) { s_set = by ? s_set + by : (s_set + 1) % TROPHY_SETS; s_scroll = 0; }
        break;
    }
}

/* ---------------------------------------------------------------------------
 * The mouse, the keys, a controller
 * -----------------------------------------------------------------------*/
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_PREV, K_NEXT, K_DEFAULTS, K_PRESET };

/* The own item nearest in a direction: side by side only if there is one in that row. */
static int neighbour(int from, int dx, int dy)
{
    const D2D1_RECT_F a = s_items[from].r;
    const float ax = (a.left + a.right) / 2, ay = (a.top + a.bottom) / 2;
    int best = from;
    float least = 1e9f;
    for (int i = 0; i < s_own; i++) {
        const D2D1_RECT_F b = s_items[i].r;
        const float x = (b.left + b.right) / 2 - ax, y = (b.top + b.bottom) / 2 - ay;
        if (i == from || (dy && (y * (float)dy <= 1)) || (dx && (x * (float)dx <= 1 || fabsf(y) > 20))) continue;
        const float d = dy ? fabsf(y) * 4 + fabsf(x) : fabsf(x);
        if (d < least) { least = d; best = i; }
    }
    return best;
}

/* kind: the PS3_PAD_KIND_* it came from. */
static void key(int k, int kind)
{
    if (s_running >= 0 || s_items.empty()) return;
    s_kind = kind;
    s_mouse = { -1, -1 };   /* only one thing is lit */
    const bool first = !s_keys_used;
    s_keys_used = true;
    int& f = s_focus[s_page];
    if (f >= s_own) f = s_own ? s_own - 1 : 0;
    if (k == K_PREV || k == K_NEXT) {
        const int p = s_page == P_KEYS ? P_CONTROLS : s_page;
        page((p + (k == K_NEXT ? 1 : P_N - 1)) % P_N);
    } else if (k == K_BACK) {
        page(s_page == P_KEYS ? P_CONTROLS : P_PLAY);
    } else if (k == K_DEFAULTS || k == K_PRESET) {
        for (int i = 0; i < s_own; i++) {
            const Item it = s_items[i];
            if (k == K_DEFAULTS && (it.what == I_RESET || it.what == I_KEYS_RESET)) { act(it, 0); break; }
            if (k == K_PRESET && it.what == I_PRESET) { act({ it.r, I_PRESET, (preset_now() + 1) % 3 }, 0); break; }
        }
    } else if (s_own && (!first || (!f && s_items[0].what == I_PLAY))) {   /* else the first press only shows where one is */
        const Item it = s_items[f];
        const int dx = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : 0, dy = k == K_UP ? -1 : k == K_DOWN ? 1 : 0;
        if (k == K_OK) act(it, 0);
        else if (dx && (it.what == I_OPTION || it.what == I_SET || it.what == I_MOD)) act(it, dx);
        else if (dx && s_page == P_PLAY && !f) choose_game(dx > 0);   /* the first is Play, or the step's button */
        else if (it.what == I_TROPHY && dy) f = f + dy;   /* also those scrolled away; the first one's top is the game */
        else f = neighbour(f, dx, dy);
        if (f >= s_own) f = s_own - 1;
    }
    redraw();
}

/* The controllers' buttons as they are now: one that is new does its work, a direction held does it again. */
static void pads(unsigned b, int kind)
{
    static int last, repeat;
    static ULONGLONG next;
    const ULONGLONG now = GetTickCount64();
    const int k = b & CELL_PAD_CTRL_CROSS ? K_OK : b & CELL_PAD_CTRL_START ? K_OK : b & CELL_PAD_CTRL_CIRCLE ? K_BACK : b & CELL_PAD_CTRL_L1 ? K_PREV
                : b & CELL_PAD_CTRL_R1 ? K_NEXT : b & CELL_PAD_CTRL_SQUARE ? K_DEFAULTS : b & CELL_PAD_CTRL_TRIANGLE ? K_PRESET
                : b & CELL_PAD_CTRL_UP ? K_UP : b & CELL_PAD_CTRL_DOWN ? K_DOWN : b & CELL_PAD_CTRL_LEFT ? K_LEFT
                : b & CELL_PAD_CTRL_RIGHT ? K_RIGHT : K_NONE;
    if (k != last) {
        last = k;
        repeat = k >= K_UP && k <= K_RIGHT;
        next = now + 400;
    } else if (repeat && now >= next) {
        next = now + 110;
    } else {
        return;
    }
    if (!k) return;
    if (s_capture < 0) {
        key(k, kind);
    } else if (k == K_BACK) {   /* the wait for a key of the keyboard */
        s_capture = -1;
        redraw();
    }
}

static void poll_pads(void)
{
    if (s_running >= 0 || GetForegroundWindow() != s_hwnd) return;
    u16 b;
    int kind;
    const int n = ps3_pad_controllers_read(&b, &kind);
    if (n != s_pads || (n && kind != s_pads_kind)) {
        s_pads = n;
        s_pads_kind = kind;
        redraw();
    }
    static bool held;   /* what was pressed in the game that ended is not meant for here */
    static ULONGLONG seen;
    const ULONGLONG now = GetTickCount64();
    if (now - seen > 500) held = true;
    seen = now;
    if (!b) held = false;
    if (!held) pads(b, kind);
}

/* The window's size for a scale of the monitor it is on, less if it would not fit there. */
static void place(int dpi, const RECT* at_rc, bool centre)
{
    RECT nc = {};
    AdjustWindowRectExForDpi(&nc, (DWORD)GetWindowLongW(s_hwnd, GWL_STYLE), FALSE, 0, (UINT)dpi);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromRect(at_rc, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& a = mi.rcWork;
    const float ncw = (float)(nc.right - nc.left), nch = (float)(nc.bottom - nc.top);
    s_scale = (float)dpi / 96;
    s_scale = fminf(s_scale, fminf(((float)(a.right - a.left) - ncw) / W, ((float)(a.bottom - a.top) - nch) / H));
    const int w = (int)lroundf(W * s_scale + ncw), h = (int)lroundf(H * s_scale + nch);
    int x = centre ? (a.left + a.right - w) / 2 : at_rc->left, y = centre ? (a.top + a.bottom - h) / 2 : at_rc->top;
    if (y < a.top) y = a.top;
    target_release();
    SetWindowPos(s_hwnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        draw(ps.hdc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        place(HIWORD(w), (const RECT*)l, false);
        redraw();
        return 0;
    case WM_MOUSEMOVE: {
        const D2D1_POINT_2F p = { (float)GET_X_LPARAM(l) / s_scale, (float)GET_Y_LPARAM(l) / s_scale };
        if (p.x == s_mouse.x && p.y == s_mouse.y) return 0;
        static LPARAM still;   /* Windows also sends one when the window changes under a mouse at rest */
        if (l == still) return 0;
        still = l;
        s_mouse = p;
        s_keys_used = false;
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        redraw();
        return 0;
    }
    case WM_MOUSELEAVE:
        s_mouse = { -1, -1 };
        redraw();
        return 0;
    case WM_MOUSEWHEEL:
        if (s_page == P_TROPHIES) {
            s_keys_used = false;
            s_scroll -= (float)GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * TROW * 1.5f;
            redraw();
        }
        return 0;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN: {
        if (s_capture >= 0) {
            set_key(m == WM_LBUTTONDOWN ? "MouseLeft" : m == WM_RBUTTONDOWN ? "MouseRight" : m == WM_MBUTTONDOWN ? "MouseMiddle"
                    : HIWORD(w) == XBUTTON1 ? "Mouse4" : "Mouse5");
            redraw();
            return 0;
        }
        if (m != WM_LBUTTONDOWN) return 0;
        s_kind = PS3_PAD_KIND_NONE;
        const D2D1_POINT_2F p = { (float)GET_X_LPARAM(l) / s_scale, (float)GET_Y_LPARAM(l) / s_scale };
        for (const Choice& c : std::vector<Choice>(s_choices)) {
            if (!in(c.r, p)) continue;
            if (c.what == I_OPTION) set_option(*origins_option(c.n), c.value);
            else if (c.what == I_MOD) switch_mod(c.n, c.value != 0);
            else if (c.value != s_set) { s_set = c.value; s_scroll = 0; }
            redraw();
            return 0;
        }
        for (size_t i = 0; i < s_items.size(); i++) {
            const Item it = s_items[i];
            if (!in(it.r, p)) continue;
            if ((int)i < s_own) s_focus[s_page] = (int)i;
            act(it, 0);
            redraw();
            break;
        }
        return 0;
    }
    case WM_SYSKEYDOWN:
        if (s_capture < 0) break;
        [[fallthrough]];
    case WM_KEYDOWN: {
        if (s_capture >= 0) {
            if (w == VK_SHIFT) w = MapVirtualKeyW((UINT)(l >> 16) & 0xFF, MAPVK_VSC_TO_VK_EX);
            if (w == VK_CONTROL) w = l & (1 << 24) ? VK_RCONTROL : VK_LCONTROL;
            if (w == VK_ESCAPE) s_capture = -1;
            else if (w == VK_DELETE) set_key("");
            else if (const char* n = ps3_pad_key_name((int)w)) set_key(n);
            else MessageBeep(MB_OK);
            redraw();
            return 0;
        }
        if (l & (1 << 30) && (w == VK_RETURN || w == VK_SPACE)) return 0;   /* held since the game */
        const int k = w == VK_UP ? K_UP : w == VK_DOWN ? K_DOWN : w == VK_LEFT ? K_LEFT : w == VK_RIGHT ? K_RIGHT : w == VK_RETURN || w == VK_SPACE ? K_OK
                    : w == VK_ESCAPE ? K_BACK : w == VK_PRIOR ? K_PREV : w == VK_NEXT ? K_NEXT : K_NONE;
        if (k) key(k, PS3_PAD_KIND_KEYBOARD);
        return 0;
    }
    case WM_TIMER:
        poll_pads();
        move_chain();
        return 0;
    case WM_PADS:
        pads((unsigned)w, (int)l);
        return 0;
    case WM_SHOWN:
        s_up = true;
        ShowWindow(h, SW_HIDE);
        return 0;
    case WM_ENDED:
        ended((long long)l);
        redraw();
        return 0;
    case WM_DISC:
        s_disc = (int)l;
        look_code();
        progress_read();
        trophy_pictures_release();
        redraw();
        return 0;
    case WM_BUILD:
        if (!builder_state().running) look_code();
        redraw();
        return 0;
    case WM_CLOSE:
        if (s_running >= 0) return 0;   /* its game is on the way */
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* The titles' type: Windows' Sitka, else Georgia. */
static const wchar_t* title_family(void)
{
    IDWriteFontCollection* c = NULL;
    UINT32 i;
    BOOL there = FALSE;
    if (SUCCEEDED(s_dw->GetSystemFontCollection(&c))) c->FindFamilyName(L"Sitka Banner", &i, &there);
    drop(c);
    return there ? L"Sitka Banner" : L"Georgia";
}

/* The card a game takes unless the settings say otherwise: the fastest. */
static std::wstring card_name(void)
{
    IDXGIFactory6* f = NULL;
    IDXGIAdapter1* a = NULL;
    DXGI_ADAPTER_DESC1 d = {};
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)))) a->GetDesc1(&d);
    drop(a);
    drop(f);
    return d.Description;
}

static IDWriteTextFormat* font(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight)
{
    IDWriteTextFormat* f = NULL;
    if (FAILED(s_dw->CreateTextFormat(family, NULL, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f))) return NULL;
    IDWriteInlineObject* dots = NULL;
    const DWRITE_TRIMMING t = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    if (SUCCEEDED(s_dw->CreateEllipsisTrimmingSign(f, &dots))) f->SetTrimming(&t, dots);
    drop(dots);
    return f;
}

int origins_launcher(void)
{
    static const wchar_t cls[] = L"OriginsRLauncher";
    if (HWND other = FindWindowW(cls, NULL)) {   /* one is enough, and it may be waiting for its game */
        if (IsWindowVisible(other)) SetForegroundWindow(other);
        return 0;
    }
    i18n_set(ps3_settings_str("system", "menu_language", "ORIGINS_LANG", "auto"));
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &s_d2d)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&s_dw)) ||
        !(s_f_text = font(L"Segoe UI", 15, DWRITE_FONT_WEIGHT_NORMAL)) || !(s_f_bold = font(L"Segoe UI", 15, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        !(s_f_small = font(L"Segoe UI", 12.5f, DWRITE_FONT_WEIGHT_NORMAL)) || !(s_f_big = font(L"Segoe UI", 18, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        !(s_f_chip = font(L"Segoe UI", 12, DWRITE_FONT_WEIGHT_BOLD)) || !(s_f_name = font(title_family(), 20, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        !(s_f_page = font(title_family(), 34, DWRITE_FONT_WEIGHT_SEMI_BOLD)) || !(s_f_head = font(title_family(), 64, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        FAILED(s_f_small->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 15.5f, 12.5f)) ||
        FAILED(s_f_head->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 66, 54))) {
        MessageBoxW(NULL, L"Direct2D could not be started.", L"Origins-R", MB_OK | MB_ICONERROR);
        return 1;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512) /* IDC_ARROW */);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);
    s_hwnd = CreateWindowExW(0, cls, L"Origins-R", WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, (int)W, (int)H,
                             NULL, NULL, wc.hInstance, NULL);
    if (!s_hwnd) return 1;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(s_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    RECT r;
    GetWindowRect(s_hwnd, &r);
    place((int)GetDpiForWindow(s_hwnd), &r, true);
    s_game = !strcmp(ps3_settings_str("launcher", "game", NULL, "coo"), "gos");
    s_at = (float)s_game;
    s_card = card_name();
    progress_read();
    find_disc(L"");
    ShowWindow(s_hwnd, SW_SHOW);
    SetForegroundWindow(s_hwnd);
    SetTimer(s_hwnd, 1, 15, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    builder_stop();
    target_release();
    CoUninitialize();
    return 0;
}

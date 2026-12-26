/*
 * Origins-R -- the launcher
 *
 * What the executable shows when it is started by itself: the two games and the disc's own menu to play, the settings of
 * options.cpp (the same file as the menu in the games, which has most of them too), the keyboard's keys and the trophies.
 * It mounts the disc image again after a restart of Windows (session.cpp), starts each game as a process of its own,
 * waits hidden, and comes back when the game is closed, with a word on it if that was not the player's doing.
 *
 * In a release the games' code is not there at first: the Play page then has what it takes instead, one step after the
 * other (step_now): the disc, an RPCS3 to decrypt with, and the build (builder.cpp) with how far it is.
 *
 * The pictures are the disc's: PIC1.PNG and ICON0.PNG, and each trophy set's ICON0.PNG. None is in the repository.
 *
 * Drawn with Direct2D, all of it on each change; draw() also notes what can be clicked and chosen (s_items). The mouse,
 * the keyboard (arrows, Enter, PgUp and PgDn) and an XInput controller go through the same items.
 */
#include <windows.h>
#include <windowsx.h>
#undef DrawText   /* ID2D1RenderTarget has one */
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <xinput.h>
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
#include "options.h"
#include "session.h"
#include "textures.h"
#include "trophies.h"
#include "version.h"
#include "libs/codec/stb_image.h"
#include "ps3emu/ps3_settings.h"

extern "C" const char* ps3_pad_key_name(int vk);   /* libs/input/cellPad.c */

enum : unsigned { C_BG = 0x120A1C, C_SIDE = 0x0D0715, C_CARD = 0x1C1129, C_ROW = 0x2C1C42, C_LINE = 0x3B2556, C_TEXT = 0xF4EAD6,
                  C_MUTED = 0xBBA9C8, C_DIM = 0x7C6A8C, C_GOLD = 0xFFCC6A, C_RED = 0xE0604C };
enum { P_PLAY, P_GRAPHICS, P_DISPLAY, P_CONTROLS, P_SYSTEM, P_CHEATS, P_MODS, P_TROPHIES, P_N, P_KEYS = P_N, P_ALL };
/* What an item does; its number says to what. */
enum { I_PAGE, I_PLAY, I_OPTION, I_KEYS, I_KEY, I_KEYS_RESET, I_BACK, I_RESET, I_DISC, I_SAVES, I_LOGS, I_SET, I_TROPHY, I_MODS, I_MOD,
       I_RPCS3, I_FETCH, I_BUILD, I_STOP, I_LOG };
enum { WM_SHOWN = WM_APP + 1, WM_ENDED, WM_DISC, WM_BUILD };

static const float W = 1100, H = 720, SIDE = 210, X0 = SIDE + 36, X1 = W - 36;

struct Item { D2D1_RECT_F r; int what, n; };
static std::vector<Item> s_items;        /* of the last drawing; the page's own come first, the pages last */
static int s_page, s_focus[P_ALL], s_own; /* s_own: how many are the page's own */
static bool s_keys_used;                 /* the chosen item is marked once the keyboard or a controller is in use */
static D2D1_POINT_2F s_mouse = { -1, -1 };
static HWND s_hwnd;
static float s_scale = 1;                /* pixels to a unit */
static int s_disc = -1;                  /* DISC_*, -1 while it is looked for */
static int s_code = CODE_NONE;           /* CODE_*, looked at with the disc and after a build */
static bool s_programs;                  /* the decrypted programs, too */
static std::wstring s_rpcs3;             /* the one picked, or "download" */
static int s_running = -1;               /* the program started */
static bool s_up;                        /* and its window is there */
static std::wstring s_note;              /* the line under the games, bad news in red */
static bool s_note_bad;
static int s_capture = -1;               /* the key that waits for one */
static float s_scroll;
static std::vector<Mod> s_mods;          /* as they were when the page was opened */
static int s_set;                        /* the trophy page's game */
static Trophies s_trophies[TROPHY_SETS];

static ID2D1Factory* s_d2d;
static IDWriteFactory* s_dw;
/* Drawn into the window's DC. Direct2D's own window target presents the old way, which Windows can leave out without an
 * error: the launcher was seen as an empty white window while the firewall's question was open. */
static ID2D1DCRenderTarget* s_rt;
static ID2D1SolidColorBrush* s_br;
static IDWriteTextFormat *s_f_text, *s_f_bold, *s_f_small, *s_f_title, *s_f_head;
static ID2D1Bitmap *s_bm_back, *s_bm_logo, *s_bm_set[TROPHY_SETS], *s_bm_trophy[TROPHY_SETS][PS3_TROPHY_SET_MAX];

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
    s_br->SetColor(D2D1::ColorF(rgb, a));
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

static ID2D1Bitmap* disc_picture(const char* name)
{
    const char* vfs = getenv("PS3_VFS_ROOT");
    FILE* f = fopen((std::string(vfs ? vfs : "") + "/PS3_GAME/" + name).c_str(), "rb");
    if (!f) return NULL;
    int w, h, n;
    unsigned char* p = stbi_load_from_file(f, &w, &h, &n, 4);
    fclose(f);
    return bitmap(p, w, h);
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

static void target_release(void)
{
    for (int i = 0; i < TROPHY_SETS; i++) {
        drop(s_bm_set[i]);
        for (ID2D1Bitmap*& b : s_bm_trophy[i]) drop(b);
    }
    drop(s_bm_back);
    drop(s_bm_logo);
    drop(s_br);
    drop(s_rt);
}

/* The disc's pictures, once it is there. */
static void pictures(void)
{
    if (s_disc != DISC_OK || s_bm_back) return;
    s_bm_back = disc_picture("PIC1.PNG");
    s_bm_logo = disc_picture("ICON0.PNG");
    for (int i = 0; i < TROPHY_SETS; i++) s_bm_set[i] = set_picture(s_trophies[i].set.path, "ICON0.PNG");
}

static bool target(void)
{
    if (s_rt) return true;
    const float dpi = 96 * s_scale;
    const D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    if (FAILED(s_d2d->CreateDCRenderTarget(&p, &s_rt))) return false;
    s_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return SUCCEEDED(s_rt->CreateSolidColorBrush(D2D1::ColorF(0), &s_br));
}

/* Notes an item, and tells whether it is under the mouse or chosen with the keys. */
static bool item(D2D1_RECT_F r, int what, int n)
{
    s_items.push_back({ r, what, n });
    return in(r, s_mouse) || (s_keys_used && what != I_PAGE && (int)s_items.size() - 1 == s_focus[s_page]);
}

static void button(D2D1_RECT_F r, const std::wstring& s, bool hot, bool gold = false)
{
    if (gold) box(r, hot ? 0xFFDD98 : C_GOLD, 6);
    else box(r, hot ? C_LINE : C_ROW, 6);
    text(s, s_f_bold, r, gold ? C_BG : C_TEXT, CENTRE);
}

static void draw_sidebar(void)
{
    static const char* const names[P_N] = { "Play", "Graphics", "Display", "Controls", "System", "Cheats", "Mods", "Trophies" };
    box(R(0, 0, SIDE, H), C_SIDE);
    text(L"Origins-R", s_f_title, R(28, 26, SIDE, 66), C_GOLD);
    for (int i = 0; i < P_N; i++) {
        const D2D1_RECT_F r = R(14, 96 + 46.0f * (float)i, SIDE - 14, 96 + 46.0f * (float)i + 40);
        const bool on = i == s_page || (i == P_CONTROLS && s_page == P_KEYS), hot = item(r, I_PAGE, i);
        if (on || hot) box(r, on ? C_ROW : C_CARD, 6);
        if (on) box(R(14, r.top + 10, 17, r.bottom - 10), C_GOLD, 1.5f);
        text(tr(names[i]), on ? s_f_bold : s_f_text, R(32, r.top, r.right, r.bottom), on ? C_TEXT : C_MUTED);
    }
    if (s_keys_used)
        text(tr("Arrows: choose\nEnter: open\nPgUp, PgDn: page"), s_f_small, R(28, H - 100, SIDE - 8, H - 46), C_DIM, LEFT, true);
    text(wide(ORIGINS_VERSION), s_f_small, R(28, H - 40, SIDE - 8, H - 16), C_DIM);
}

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

/* The line under the games while something is still to be done, with one or two buttons beside it. */
static void draw_step(int step, const Build& b)
{
    const D2D1_RECT_F b1 = R(X1 - 200, H - 104, X1, H - 66), b2 = R(X1 - 200, H - 58, X1, H - 20);
    const D2D1_RECT_F t = R(X0, H - 106, b1.left - 24, H - 16);
    if (step == STEP_NO_KIT) {
        text(tr("The games' code is not built, and the kit folder is not beside the program: unpack the whole download again."), s_f_text, t,
             C_RED, LEFT, true);
    } else if (step == STEP_RPCS3) {
        text(tr("RPCS3 is needed once, to decrypt the games' programs. Choose the one you have, or let the launcher download the "
                "official build (it is removed afterwards). Then the games' code is built on this PC, in about 10 minutes."), s_f_text, t,
             C_MUTED, LEFT, true);
        button(b1, tr("Choose rpcs3.exe..."), item(b1, I_RPCS3, 0), true);
        button(b2, tr("Download RPCS3"), item(b2, I_FETCH, 0));
    } else if (step == STEP_BUILD) {
        text(tr(s_code == CODE_OLD ? "The games' code is from another version. It has to be built again, in about 10 minutes."
                                   : "The games' code is built on this PC from your disc, once: about 10 minutes."), s_f_text, t, C_MUTED, LEFT, true);
        button(b1, tr("Build"), item(b1, I_BUILD, 0), true);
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
        text(s, s_f_text, R(t.left, t.top, t.right, t.top + 24), C_TEXT);
        text(m, s_f_text, R(t.left, t.top, t.right, t.top + 24), C_MUTED, RIGHT);
        const float y = t.top + 32;
        box(R(t.left, y, t.right, y + 8), C_LINE, 4);
        if (b.permille > 8) box(R(t.left, y, t.left + (t.right - t.left) * (float)b.permille / 1000, y + 8), C_GOLD, 4);
        text(tr("You can use the PC meanwhile. Stopped or closed, it goes on from there the next time."), s_f_small,
             R(t.left, y + 14, t.right, t.bottom), C_MUTED, LEFT, true);
        button(b1, tr("Stop"), item(b1, I_STOP, 0));
    }
}

static void draw_play(void)
{
    if (s_bm_back) {   /* the right of it, where Kratos stands, whatever is cut */
        const D2D1_SIZE_F z = s_bm_back->GetSize();
        const float w = (W - SIDE) / H * z.height;
        s_rt->DrawBitmap(s_bm_back, R(SIDE, 0, W, H), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, R(z.width - w, 0, z.width, z.height));
        ID2D1GradientStopCollection* st = NULL;
        ID2D1LinearGradientBrush* g = NULL;
        const D2D1_GRADIENT_STOP stops[] = { { 0, D2D1::ColorF(C_BG, 0) }, { 0.55f, D2D1::ColorF(C_BG, 0.75f) }, { 1, D2D1::ColorF(C_BG, 1) } };
        if (SUCCEEDED(s_rt->CreateGradientStopCollection(stops, 3, &st)) &&
            SUCCEEDED(s_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, 250 }, { 0, H }), st, &g)))
            s_rt->FillRectangle(R(SIDE, 250, W, H), g);
        drop(g);
        drop(st);
    }
    if (s_bm_logo) {
        s_rt->DrawBitmap(s_bm_logo, R(X0 - 14, 14, X0 - 14 + 320, 14 + 176));
    } else {
        text(L"God of War: Origins Collection", s_f_title, R(X0, 40, X1, 80), C_TEXT);
    }

    static const wchar_t* const games[] = { L"Chains of Olympus", L"Ghost of Sparta" };
    const Build b = builder_state();
    const int step = step_now(b);
    const bool can = step == STEP_PLAY && s_running < 0;
    const float top = 412, cw = (X1 - X0 - 24) / 2;
    for (int i = 0; i < TROPHY_SETS; i++) {
        const float x = X0 + (cw + 24) * (float)i;
        const D2D1_RECT_F r = R(x, top, x + cw, top + 182);
        const bool hot = can && item(r, I_PLAY, i + 1);
        box(r, hot ? C_ROW : C_CARD, 10, 0.94f);
        if (hot) s_rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 10, 10), ink(C_GOLD), 1.5f);
        if (s_bm_set[i]) s_rt->DrawBitmap(s_bm_set[i], R(x + 16, top + 16, x + 176, top + 104));
        text(games[i], s_f_head, R(x + 192, top + 16, x + cw - 8, top + 44), C_TEXT);
        const Trophies& t = s_trophies[i];
        if (t.set.count) {
            wchar_t b[64];
            swprintf(b, 64, L"%d / %d", t.won_n, t.set.count);
            text(tr("Trophies") + L"  " + b, s_f_small, R(x + 192, top + 48, x + cw - 16, top + 68), C_MUTED);
            box(R(x + 192, top + 76, x + cw - 16, top + 81), C_LINE, 2.5f);
            if (t.won_n) box(R(x + 192, top + 76, x + 192 + (cw - 208) * (float)t.won_n / (float)t.set.count, top + 81), C_GOLD, 2.5f);
        }
        if (can) button(R(x + 16, top + 124, x + cw - 16, top + 166), tr("Play"), hot, true);
        else button(R(x + 16, top + 124, x + cw - 16, top + 166),
                    s_running == i + 1 ? tr(s_up ? "Running" : "Starting...") : tr("Play"), false);
    }

    const D2D1_RECT_F m = R(X1 - 190, H - 88, X1, H - 48);
    std::wstring note = s_note;
    bool bad = s_note_bad;
    if (s_disc == -1) {
        note = tr("Looking for the disc...");
    } else if (s_disc != DISC_OK) {
        static const char* const why[] = { "", "Choose your disc image (.iso) of God of War: Origins Collection, or its folder.",
            "The disc image is no longer where it was. Choose it again.", "Windows could not mount the disc image.",
            "This is another game. The port plays God of War: Origins Collection, BCUS98289.",
            "The game's files could not be linked into the vfs folder." };
        note = tr(why[s_disc]);
        bad = s_disc != DISC_NONE;
    }
    if (step != STEP_DISC && step != STEP_PLAY) {
        draw_step(step, b);
        return;
    }
    text(note, s_f_text, R(X0, m.top - 2, m.left - 20, m.bottom + 24), bad ? C_RED : C_MUTED, LEFT, true);
    if (s_disc > DISC_OK) button(m, tr("Choose..."), item(m, I_DISC, 0), true);
    else if (can) button(m, tr("Disc menu"), item(m, I_PLAY, 0));
}

static void title(const char* s, const char* sub = NULL)
{
    text(tr(s), s_f_title, R(X0, 26, X1, 66), C_TEXT);
    if (sub) text(tr(sub), s_f_small, R(X0, 64, X1, 84), C_MUTED);
}

/* A row's back, label and description; the right 330 are its control's. */
static bool row(float y, int what, int n, const std::wstring& label, const std::wstring& desc)
{
    const D2D1_RECT_F r = R(X0 - 14, y, X1 + 14, y + 56);
    const bool hot = item(r, what, n);
    box(r, hot ? C_ROW : C_CARD, 6);
    text(label, s_f_text, R(X0, y + 2, X1 - 300, y + 23), C_TEXT);
    text(desc, s_f_small, R(X0, y + 23, X1 - 300, y + 57), C_MUTED, LEFT, true);
    return hot;
}

static const float ROW = 58.5f;

static void draw_switch(float y, bool on, const std::wstring& s, bool hot)
{
    box(R(X1 - 48, y + 16, X1, y + 40), on ? C_GOLD : C_LINE, 12);
    box(on ? R(X1 - 21, y + 19, X1 - 3, y + 37) : R(X1 - 45, y + 19, X1 - 27, y + 37), on ? C_BG : C_MUTED, 9);
    text(s, s_f_bold, R(X1 - 256, y, X1 - 60, y + 56), hot ? C_GOLD : C_TEXT, RIGHT);
}

/* The arrows of the option rows; a click left of the middle goes back. */
static float draw_options(int tab, float y)
{
    for (int i = 0; i < origins_option_count(); i++) {
        const Option& o = *origins_option(i);
        if (o.tab != tab) continue;
        const bool hot = row(y, I_OPTION, i, tr(o.label), tr(o.desc));
        const int v = origins_option_value(o);
        const std::wstring s = v < 0 ? wide(ps3_settings_str(o.section, o.key, NULL, o.def)) : tr(origins_option_name(o, v));
        if (o.names) {
            text(L"\u2039", s_f_head, R(X1 - 280, y, X1 - 256, y + 52), v > 0 ? (hot ? C_GOLD : C_MUTED) : C_LINE, CENTRE);
            text(L"\u203A", s_f_head, R(X1 - 24, y, X1, y + 52), v + 1 < o.n ? (hot ? C_GOLD : C_MUTED) : C_LINE, CENTRE);
            text(s, s_f_bold, R(X1 - 256, y, X1 - 24, y + 56), hot ? C_GOLD : C_TEXT, CENTRE);
        } else {
            draw_switch(y, v != 0, s, hot);
        }
        y += ROW;
    }
    return y;
}

static float draw_link(float y, int what, const char* label, const std::wstring& desc, const char* name)
{
    const bool hot = row(y, what, 0, tr(label), desc);
    button(R(X1 - 130, y + 11, X1, y + 45), tr(name), hot);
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
    const size_t most = (size_t)((H - 30 - y) / ROW);
    for (size_t i = 0; i < s_mods.size(); i++) {
        const Mod& m = s_mods[i];
        if (i + 1 == most && s_mods.size() > most) {   /* no room for the rest: they are on or off as they were */
            wchar_t b[64];
            swprintf(b, 64, L"+ %d", (int)(s_mods.size() - i));
            text(b, s_f_text, R(X0, y, X1, y + 40), C_MUTED);
            return;
        }
        wchar_t b[128];
        swprintf(b, 128, tr("%d pictures, %d MB").c_str(), m.pictures, (int)((m.bytes + 0xFFFFF) >> 20));
        const bool hot = row(y, I_MOD, (int)i, m.name, b);
        draw_switch(y, m.on, tr(m.on ? "On" : "Off"), hot);
        y += ROW;
    }
    if (s_mods.empty()) text(tr("No mods yet."), s_f_text, R(X0, y + 6, X1, y + 36), C_MUTED);
}

static void draw_settings(void)
{
    static const char* const names[] = { "", "Graphics", "Display", "Controls", "System", "Cheats", "Mods" };
    title(names[s_page]);
    const D2D1_RECT_F reset = R(X1 - 180, 30, X1 + 14, 62);
    float y = 82;
    if (s_page == P_CONTROLS) y = draw_link(y, I_KEYS, "Keyboard", tr("Which key is which button."), "Keys...");
    y = draw_options(page_tab(), y);
    if (s_page == P_SYSTEM) {
        y = draw_options(OPT_LAUNCHER, y);
        const wchar_t* p = session_disc_path();
        y = draw_link(y, I_DISC, "Disc", *p ? p : s_disc == DISC_OK ? tr("Found in the vfs folder.") : tr("None chosen yet."), "Choose...");
        y = draw_link(y, I_SAVES, "Saves", tr("The folder with the saves of both games."), "Open");
        draw_link(y, I_LOGS, "Logs", tr("What each session wrote down, for when something goes wrong."), "Open");
    }
    if (s_page == P_MODS) draw_mods(y);
    button(reset, tr("Defaults"), item(reset, I_RESET, 0));
}

static void draw_keys(void)
{
    title("Keyboard", s_capture >= 0 ? "Press a key or a mouse button. Esc leaves it, Delete clears it."
                                     : "Choose a line, then press its new key.");
    const float cw = (X1 - X0 + 28 - 16) / 2;
    const int half = origins_key_count() / 2;
    for (int i = 0; i < origins_key_count(); i++) {
        const Key& k = *origins_key(i);
        const float x = X0 - 14 + (cw + 16) * (float)(i / half), y = 98 + 45.0f * (float)(i % half);
        const D2D1_RECT_F r = R(x, y, x + cw, y + 41);
        const bool wait = s_capture == i, hot = item(r, I_KEY, i) || wait;
        box(r, hot ? C_ROW : C_CARD, 6);
        text(tr(k.label), s_f_text, R(x + 14, y, x + cw, y + 41), C_TEXT);
        text(wait ? tr("Press a key...") : wide(ps3_settings_str("keyboard", k.key, NULL, k.def)), s_f_bold,
             R(x + 14, y, x + cw - 14, y + 41), wait ? C_GOLD : C_MUTED, RIGHT);
    }
    const D2D1_RECT_F b = R(X0 - 14, H - 66, X0 + 126, H - 30), d = R(X1 - 126, H - 66, X1 + 14, H - 30);
    button(b, tr("Back"), item(b, I_BACK, 0));
    button(d, tr("Defaults"), item(d, I_KEYS_RESET, 0));
}

static const float TROW = 64, TTOP = 100;

static void draw_trophies(void)
{
    title("Trophies");
    const Trophies& t = s_trophies[s_set];
    const D2D1_RECT_F g = R(X1 - 440, 28, X1 + 14, 64);
    const bool hot = item(g, I_SET, 0);
    box(g, hot ? C_ROW : C_CARD, 6);
    wchar_t b[96];
    swprintf(b, 96, L"%ls   %d / %d", s_set == TROPHIES_GOS ? L"Ghost of Sparta" : L"Chains of Olympus", t.won_n, t.set.count);
    text(b, s_f_bold, g, hot ? C_GOLD : C_TEXT, CENTRE);
    text(L"\u2039", s_f_head, R(g.left, g.top - 4, g.left + 34, g.bottom), s_set ? C_GOLD : C_LINE, CENTRE);
    text(L"\u203A", s_f_head, R(g.right - 34, g.top - 4, g.right, g.bottom), s_set + 1 < TROPHY_SETS ? C_GOLD : C_LINE, CENTRE);
    if (!t.set.count) {
        text(tr("The game's trophy list could not be read."), s_f_text, R(X0, 100, X1, 140), C_MUTED);
        return;
    }
    const float most = TROW * (float)t.set.count - (H - TTOP - 16);
    if (s_keys_used && s_focus[P_TROPHIES] > 0) {   /* the chosen one in view */
        const float y = TROW * (float)(s_focus[P_TROPHIES] - 1);
        if (s_scroll > y) s_scroll = y;
        if (s_scroll < y + TROW - (H - TTOP - 16)) s_scroll = y + TROW - (H - TTOP - 16);
    }
    if (s_scroll > most) s_scroll = most;
    if (s_scroll < 0) s_scroll = 0;
    static const char* const grades[] = { "", "Platinum", "Gold", "Silver", "Bronze" };
    static const unsigned colours[] = { C_TEXT, 0xB9D3E8, 0xFFCC6A, 0xC9CDD4, 0xD08A5A };
    s_rt->PushAxisAlignedClip(R(SIDE, TTOP, W, H), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < t.set.count; i++) {
        const float y = TTOP + TROW * (float)i - s_scroll;
        D2D1_RECT_F r = R(X0 - 14, y, X1 + 14, y + TROW - 4);
        D2D1_RECT_F seen = r;
        if (seen.top < TTOP) seen.top = TTOP;
        const bool on = item(seen, I_TROPHY, i);
        if (y > H || y + TROW < TTOP) continue;
        const PS3TrophyEntry& e = t.set.t[i];
        const bool won = t.won[i], hidden = e.hidden && !won;
        const int grade = e.grade >= 1 && e.grade <= 4 ? e.grade : 0;
        box(r, on ? C_ROW : C_CARD, 6);
        if (!hidden) {
            char name[16];
            snprintf(name, sizeof name, "TROP%03d.PNG", i);
            if (!s_bm_trophy[s_set][i]) s_bm_trophy[s_set][i] = set_picture(t.set.path, name);
            if (s_bm_trophy[s_set][i]) s_rt->DrawBitmap(s_bm_trophy[s_set][i], R(X0 - 6, y + 6, X0 + 42, y + 54), won ? 1 : 0.35f);
        } else {
            text(L"?", s_f_head, R(X0 - 6, y, X0 + 42, y + 58), C_DIM, CENTRE);
        }
        text(hidden ? tr("Hidden trophy") : wide(e.name), s_f_bold, R(X0 + 58, y + 7, X1 - 170, y + 30), won ? C_TEXT : C_MUTED);
        text(hidden ? tr("What it takes is shown once it is earned.") : wide(e.detail), s_f_small, R(X0 + 58, y + 30, X1 - 170, y + 52),
             won ? C_MUTED : C_DIM);
        text(tr(grades[grade]), s_f_bold, R(X1 - 165, y + 7, X1, y + 30), won ? colours[grade] : C_DIM, RIGHT);
        const time_t when = (time_t)t.when[i];
        struct tm tm;
        if (won && when && !localtime_s(&tm, &when)) {
            wchar_t d[32];
            wcsftime(d, 32, L"%Y-%m-%d %H:%M", &tm);
            text(d, s_f_small, R(X1 - 165, y + 30, X1, y + 52), C_MUTED, RIGHT);
        }
    }
    s_rt->PopAxisAlignedClip();
}

static void draw(HDC dc)
{
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    if (!target() || FAILED(s_rt->BindDC(dc, &rc))) return;
    pictures();
    s_items.clear();
    s_rt->BeginDraw();
    s_rt->Clear(D2D1::ColorF(C_BG));
    if (s_page == P_PLAY) draw_play();
    else if (s_page == P_TROPHIES) draw_trophies();
    else if (s_page == P_KEYS) draw_keys();
    else draw_settings();
    s_own = (int)s_items.size();
    draw_sidebar();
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

static void trophies_read(void)
{
    if (s_disc == DISC_OK)
        for (int i = 0; i < TROPHY_SETS; i++) origins_trophies_read(i, &s_trophies[i]);
}

static void page(int p)
{
    s_page = p;
    s_capture = -1;
    if (p == P_TROPHIES) s_scroll = 0;
    if (p == P_MODS) s_mods = origins_mods();
}

static void step(const Option& o, int by, bool round)
{
    const int was = origins_option_value(o);
    int i = was < 0 ? 0 : was + by;
    if (i < 0) i = round ? o.n - 1 : 0;
    if (i >= o.n) i = round ? 0 : o.n - 1;
    if (i == was) return;
    ps3_settings_change(o.section, o.key, o.values[i]);
    if (!strcmp(o.key, "menu_language")) i18n_set(o.values[i]);
    keep();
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
    s_running = program;
    s_up = false;
    s_note = program ? L"" : tr("Starting...");
    s_note_bad = false;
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
    trophies_read();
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

static void set_key(const char* name)
{
    ps3_settings_change("keyboard", origins_key(s_capture)->key, name);
    s_capture = -1;
    keep();
}

/* by: -1 or 1 for left and right on it, 0 for a click or Enter. */
static void act(const Item& it, int by)
{
    if (by && it.what != I_OPTION && it.what != I_SET) return;
    switch (it.what) {
    case I_PAGE: page(it.n); break;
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
    case I_MOD:
        s_mods[(size_t)it.n].on = !s_mods[(size_t)it.n].on;
        origins_mod_switch(s_mods[(size_t)it.n].name, s_mods[(size_t)it.n].on);
        keep();
        break;
    case I_LOGS: open_folder(std::wstring(session_home()) + L"\\logs"); break;
    case I_SET:
        if (by ? s_set + by >= 0 && s_set + by < TROPHY_SETS : 1) { s_set = by ? s_set + by : (s_set + 1) % TROPHY_SETS; s_scroll = 0; }
        break;
    }
}

/* ---------------------------------------------------------------------------
 * The mouse, the keys, a controller
 * -----------------------------------------------------------------------*/
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK, K_PREV, K_NEXT };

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

static void key(int k)
{
    if (s_running >= 0 || s_items.empty()) return;
    const bool first = !s_keys_used;
    s_keys_used = true;
    s_mouse = { -1, -1 };
    int& f = s_focus[s_page];
    if (f >= s_own) f = s_own ? s_own - 1 : 0;
    if (k == K_PREV || k == K_NEXT) {
        const int p = s_page == P_KEYS ? P_CONTROLS : s_page;
        page((p + (k == K_NEXT ? 1 : P_N - 1)) % P_N);
    } else if (k == K_BACK) {
        if (s_page == P_KEYS) page(P_CONTROLS);
    } else if (s_own && !first) {   /* the first press only shows where one is */
        const Item it = s_items[f];
        const int dx = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : 0, dy = k == K_UP ? -1 : k == K_DOWN ? 1 : 0;
        if (k == K_OK) act(it, 0);
        else if (dx && (it.what == I_OPTION || it.what == I_SET)) act(it, dx);
        else if (it.what == I_TROPHY && dy) f = f + dy;   /* also those scrolled away; the first one's top is the game */
        else f = neighbour(f, dx, dy);
        if (f >= s_own) f = s_own - 1;
    }
    redraw();
}

typedef DWORD (WINAPI *xinput_fn)(DWORD, XINPUT_STATE*);
static void poll_pad(void)
{
    static xinput_fn get;
    static bool tried;
    static int last, repeat;
    static ULONGLONG next, looked;
    static DWORD which = XUSER_MAX_COUNT;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        get = m ? (xinput_fn)(void*)GetProcAddress(m, "XInputGetState") : NULL;
    }
    if (!get || GetForegroundWindow() != s_hwnd) return;
    const ULONGLONG now = GetTickCount64();
    XINPUT_STATE st = {};
    if (which == XUSER_MAX_COUNT || get(which, &st)) {   /* asking for one that is not there takes long: seldom */
        which = XUSER_MAX_COUNT;
        if (now - looked < 2000) return;
        looked = now;
        for (DWORD i = 0; i < XUSER_MAX_COUNT && which == XUSER_MAX_COUNT; i++)
            if (!get(i, &st)) which = i;
        if (which == XUSER_MAX_COUNT) return;
    }
    const XINPUT_GAMEPAD& g = st.Gamepad;
    const WORD b = g.wButtons;
    const int k = b & XINPUT_GAMEPAD_A ? K_OK : b & XINPUT_GAMEPAD_B ? K_BACK : b & XINPUT_GAMEPAD_LEFT_SHOULDER ? K_PREV
                : b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? K_NEXT : b & XINPUT_GAMEPAD_DPAD_UP || g.sThumbLY > 18000 ? K_UP
                : b & XINPUT_GAMEPAD_DPAD_DOWN || g.sThumbLY < -18000 ? K_DOWN : b & XINPUT_GAMEPAD_DPAD_LEFT || g.sThumbLX < -18000 ? K_LEFT
                : b & XINPUT_GAMEPAD_DPAD_RIGHT || g.sThumbLX > 18000 ? K_RIGHT : K_NONE;
    if (k != last) {
        last = k;
        repeat = k >= K_UP && k <= K_RIGHT;
        next = now + 400;
        if (k && s_capture < 0) key(k);
    } else if (repeat && now >= next) {
        next = now + 110;
        if (s_capture < 0) key(k);
    }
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
        const D2D1_POINT_2F p = { (float)GET_X_LPARAM(l) / s_scale, (float)GET_Y_LPARAM(l) / s_scale };
        for (size_t i = 0; i < s_items.size(); i++) {
            const Item it = s_items[i];
            if (!in(it.r, p)) continue;
            if ((int)i < s_own) s_focus[s_page] = (int)i;
            const bool arrows = (it.what == I_OPTION && origins_option(it.n)->names) || it.what == I_SET;
            const float from = it.what == I_SET ? it.r.left : X1 - 280, to = it.what == I_SET ? it.r.right : X1 + 14;
            if (arrows && p.x >= from && p.x < from + 40) act(it, -1);
            else if (arrows && p.x >= to - 40) act(it, 1);
            else act(it, 0);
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
        const int k = w == VK_UP ? K_UP : w == VK_DOWN ? K_DOWN : w == VK_LEFT ? K_LEFT : w == VK_RIGHT ? K_RIGHT : w == VK_RETURN || w == VK_SPACE ? K_OK
                    : w == VK_ESCAPE ? K_BACK : w == VK_PRIOR ? K_PREV : w == VK_NEXT ? K_NEXT : K_NONE;
        if (k) key(k);
        return 0;
    }
    case WM_TIMER:
        poll_pad();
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
        trophies_read();
        target_release();   /* the pictures again */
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

static IDWriteTextFormat* font(float size, DWRITE_FONT_WEIGHT weight)
{
    IDWriteTextFormat* f = NULL;
    if (FAILED(s_dw->CreateTextFormat(L"Segoe UI", NULL, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &f))) return NULL;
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
        !(s_f_text = font(15, DWRITE_FONT_WEIGHT_NORMAL)) || !(s_f_bold = font(15, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        !(s_f_small = font(12, DWRITE_FONT_WEIGHT_NORMAL)) || !(s_f_title = font(26, DWRITE_FONT_WEIGHT_SEMI_BOLD)) ||
        !(s_f_head = font(19, DWRITE_FONT_WEIGHT_SEMI_BOLD))) {
        MessageBoxW(NULL, L"Direct2D could not be started.", L"Origins-R", MB_OK | MB_ICONERROR);
        return 1;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512) /* IDC_ARROW */);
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
    find_disc(L"");
    ShowWindow(s_hwnd, SW_SHOW);
    SetForegroundWindow(s_hwnd);
    SetTimer(s_hwnd, 1, 40, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    builder_stop();
    target_release();
    CoUninitialize();
    return 0;
}

/*
 * Origins-R -- the menu over the running game (system.game_menu, on by default)
 *
 * F1, or L3 alone held for half a second, opens it: the settings of options.cpp. A change is kept in the
 * settings file. The fifth tab lists the trophies of both games. Most settings take effect at once; what the renderer or the title takes only at its start says so, and has it
 * the next time a game is started (from the disc's menu, too: each program is its own process).
 *
 * The title is held still meanwhile (main.cpp, frame_clock), but for a movie, which goes on. The pad comes through
 * cellPad's filter, the keys from the window's thread. The panel is drawn here with GDI, on a thread of its own, and
 * handed to the renderer as a picture.
 */
#include "../ps3recomp/libs/input/cellPad.h"
#include "../ps3recomp/libs/video/rsx_d3d12_backend.h"
#include "ps3emu/ps3_settings.h"
#include "game_menu.h"
#include "options.h"
#include "i18n.h"
#include "trophies.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <string>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

enum { B_L3 = 0x02, B_UP = 0x10, B_RIGHT = 0x20, B_DOWN = 0x40, B_LEFT = 0x80, B_L1 = 0x0400, B_R1 = 0x0800,
       B_CIRCLE = 0x2000, B_CROSS = 0x4000 };
enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_NEXT, A_BACK, A_TAB_LEFT, A_TAB_RIGHT, A_TOGGLE };
enum { MAX_ROWS = 32 };

static int s_enabled;
static HANDLE s_wake;                /* the panel is to be drawn again */
static CRITICAL_SECTION s_lock;      /* over the next ones, and the translations */
static int s_tab, s_row[OPT_TABS];
static Trophies s_trophies;          /* the set the last tab shows, and which */
static int s_set = TROPHIES_COO, s_set_read;
static ULONGLONG s_dirty;            /* a change not yet in the file: since when */
static volatile LONG s_open;
static volatile LONG s_key_at;       /* when the window last had a key of the menu's (GetTickCount) */

int origins_menu_open(void) { return s_open; }

/* FSR 3.1 / 4.1 is made with the renderer: to it or away from it is for the next start. Between the others, at once. */
static int scaling_waits(const Option& o)
{
    if (strcmp(o.key, "scaling")) return 0;
    const int v = origins_option_value(o);
    return !rsx_d3d12_backend_live(o.section, o.key) || (v >= 0 && !strcmp(o.values[v], "fsr3"));
}

/* A setting for the next start is always there; one for now, when this session can change it. */
static int available(const Option& o)
{
    if (o.next_start || !strcmp(o.key, "scaling") || !strcmp(o.key, "mode")) return 1;
    if (!strcmp(o.section, "graphics") || !strcmp(o.section, "display")) return rsx_d3d12_backend_live(o.section, o.key);
    return 1;
}

static int rows(int tab, const Option* out[MAX_ROWS])
{
    int n = 0;
    for (int i = 0; i < origins_option_count() && n < MAX_ROWS; i++) {
        const Option* o = origins_option(i);
        if ((o->tab == tab || (tab == OPT_GRAPHICS && o->tab == OPT_MODS)) && origins_option_applies(*o) && available(*o)) out[n++] = o;
    }
    return n;
}

/* Which of the option's values it has now, -1 for one that is not among them. */
static int value_of(const Option& o)
{
    if (!strcmp(o.key, "mode")) return rsx_d3d12_backend_borderless();   /* F11 changes it too */
    return origins_option_value(o);
}

static void change(const Option& o, int by, int round)
{
    const int was = value_of(o);
    int i = was < 0 ? 0 : was + by;
    if (i < 0) i = round ? o.n - 1 : 0;
    if (i >= o.n) i = round ? 0 : o.n - 1;
    if (i == was) return;
    ps3_settings_change(o.section, o.key, o.values[i]);
    s_dirty = GetTickCount64();
    if (!strcmp(o.key, "menu_language")) i18n_set(o.values[i]);
    else if (!strcmp(o.key, "mode")) rsx_d3d12_backend_set_borderless(i);
    else if (o.next_start) return;
    else if (!strcmp(o.section, "input")) ps3_pad_settings_changed();
    else if (strcmp(o.section, "system")) rsx_d3d12_backend_settings_changed();
}

/* The trophies: the first row is the game, a row for each trophy after it. */
static void act_trophies(int a)
{
    int& row = s_row[OPT_TROPHIES];
    const int n = s_trophies.set.count + 1;
    if (a == A_UP) row = row ? row - 1 : n - 1;
    else if (a == A_DOWN) row = row + 1 < n ? row + 1 : 0;
    else if ((a == A_LEFT && s_set) || (a == A_RIGHT && s_set + 1 < TROPHY_SETS) || (a == A_NEXT && !row)) {
        s_set = (s_set + 1) % TROPHY_SETS;
        s_set_read = 0;
        row = 0;
    }
}

static void act(int a)
{
    EnterCriticalSection(&s_lock);
    if (a == A_TOGGLE || (a == A_BACK && s_open)) {
        s_set_read = 0;   /* more may have been won since */
        InterlockedExchange(&s_open, !s_open);
    } else if (s_open && s_tab == OPT_TROPHIES && a != A_TAB_LEFT && a != A_TAB_RIGHT) {
        act_trophies(a);
    } else if (s_open) {
        const Option* r[MAX_ROWS];
        const int n = rows(s_tab, r);
        int& row = s_row[s_tab];
        if (row >= n) row = n ? n - 1 : 0;
        switch (a) {
        case A_UP: row = row ? row - 1 : n ? n - 1 : 0; break;
        case A_DOWN: row = row + 1 < n ? row + 1 : 0; break;
        case A_LEFT: if (n) change(*r[row], -1, 0); break;
        case A_RIGHT: if (n) change(*r[row], 1, 0); break;
        case A_NEXT: if (n) change(*r[row], 1, 1); break;
        case A_TAB_LEFT: s_tab = (s_tab + OPT_TABS - 1) % OPT_TABS; break;
        case A_TAB_RIGHT: s_tab = (s_tab + 1) % OPT_TABS; break;
        }
    }
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

/* ---------------------------------------------------------------------------
 * The pad and the keys
 * -----------------------------------------------------------------------*/
static int pad_report(const u16* button)
{
    static ULONGLONG l3_since, next;
    static int l3_done, held, until_released;
    static unsigned last;
    const unsigned b = (button[CELL_PAD_BTN_OFFSET_DIGITAL1] & 0xFFu) | ((button[CELL_PAD_BTN_OFFSET_DIGITAL2] & 0xFFu) << 8);
    const ULONGLONG now = GetTickCount64();
    if (b == B_L3 && s_enabled) {
        if (!l3_since) { l3_since = now; l3_done = 0; }
        if (!l3_done && now - l3_since >= 500) { l3_done = 1; act(A_TOGGLE); }
    } else {
        l3_since = 0;
    }
    if (!s_open) {   /* back in the game: what is still held was for the menu */
        last = b;
        held = A_NONE;
        if (until_released && b) return 1;
        until_released = 0;
        return 0;
    }
    if (!until_released) {   /* and what was held as it opened was for the game */
        until_released = 1;
        last = b;
    }
    const unsigned pressed = b & ~last;
    last = b;
    /* A key of the keyboard may be a button of the pad's as well: once is enough. */
    if (GetTickCount() - (DWORD)s_key_at < 700) { held = A_NONE; return 1; }

    const int circle = ps3_settings_ieq(ps3_settings_str("input", "enter_button", NULL, "cross"), "circle");
    if (pressed & (circle ? B_CROSS : B_CIRCLE)) { act(A_BACK); return 1; }
    if (pressed & (circle ? B_CIRCLE : B_CROSS)) act(A_NEXT);
    if (pressed & B_L1) act(A_TAB_LEFT);
    if (pressed & B_R1) act(A_TAB_RIGHT);

    const int x = (int)(button[CELL_PAD_BTN_OFFSET_ANALOG_LEFT_X] & 0xFFu) - 128;
    const int y = (int)(button[CELL_PAD_BTN_OFFSET_ANALOG_LEFT_Y] & 0xFFu) - 128;
    const int sx = x > 70 ? 1 : x < -70 ? -1 : 0, sy = y > 70 ? 1 : y < -70 ? -1 : 0;
    const int way = b & B_UP ? A_UP : b & B_DOWN ? A_DOWN : b & B_LEFT ? A_LEFT : b & B_RIGHT ? A_RIGHT
                  : sy && abs(y) >= abs(x) ? (sy < 0 ? A_UP : A_DOWN) : sx ? (sx < 0 ? A_LEFT : A_RIGHT) : A_NONE;
    if (way != held) {
        held = way;
        next = now + 400;
        if (way) act(way);
    } else if (way && now >= next) {
        next = now + 110;
        act(way);
    }
    return 1;
}

/* Every report of the pad: on the title's thread, and on the frame clock's while the title is held still. Not 0: the
 * title gets a pad at rest. */
static int menu_pad(const u16* button)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    const int mine = pad_report(button);
    ReleaseSRWLockExclusive(&lock);
    return mine;
}

/* A key pressed in the window, on its thread. Not 0: it was the menu's. */
static int menu_key(int vk)
{
    int a = A_NONE;
    if (vk == VK_F1) a = A_TOGGLE;
    else if (s_open)
        switch (vk) {
        case VK_UP: a = A_UP; break;
        case VK_DOWN: a = A_DOWN; break;
        case VK_LEFT: a = A_LEFT; break;
        case VK_RIGHT: a = A_RIGHT; break;
        case VK_RETURN: a = A_NEXT; break;
        case VK_ESCAPE: a = A_BACK; break;
        case VK_PRIOR: a = A_TAB_LEFT; break;
        case VK_NEXT: a = A_TAB_RIGHT; break;
        }
    if (!a) return 0;
    InterlockedExchange(&s_key_at, (LONG)GetTickCount());
    act(a);
    return 1;
}

/* ---------------------------------------------------------------------------
 * The panel
 * -----------------------------------------------------------------------*/
enum : uint32_t { C_BG = 0x120A1C, C_ROW = 0x2C1C42, C_LINE = 0x3B2556, C_TEXT = 0xF4EAD6, C_MUTED = 0xBBA9C8,
                  C_DIM = 0x7C6A8C, C_GOLD = 0xFFCC6A };

struct Canvas {
    HDC dc = NULL;
    HBITMAP bmp = NULL;
    uint32_t* px = NULL;   /* 0x00RRGGBB */
    int w = 0, h = 0;
    std::vector<uint32_t> out;
};

/* Drawn at twice its size and brought down by the average of four: GDI fits small letters to whole pixels, which spaces
 * them unevenly. */
static const int FINE = 2;
static float s_u;          /* the drawing's pixels to a unit: the window's height is 720 */
static int U(float v) { return (int)lroundf(v * s_u); }

static std::wstring wide(const char* s)
{
    wchar_t b[1024];
    const int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, b, 1024);
    return n > 0 ? std::wstring(b, (size_t)n - 1) : std::wstring();
}

/* How much of the pixel (x, y) a box with round corners covers. */
static float cover(int x, int y, const RECT& r, float rad)
{
    const float px = (float)x + 0.5f, py = (float)y + 0.5f;
    const float dx = fmaxf(fmaxf((float)r.left + rad - px, px - ((float)r.right - rad)), 0.0f);
    const float dy = fmaxf(fmaxf((float)r.top + rad - py, py - ((float)r.bottom - rad)), 0.0f);
    const float c = rad + 0.5f - sqrtf(dx * dx + dy * dy);
    return c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
}

static void box(Canvas& c, RECT r, uint32_t rgb, float rad)
{
    GdiFlush();
    for (int y = r.top < 0 ? 0 : r.top; y < r.bottom && y < c.h; y++)
        for (int x = r.left < 0 ? 0 : r.left; x < r.right && x < c.w; x++) {
            const float a = cover(x, y, r, rad);
            uint32_t& p = c.px[(size_t)y * c.w + x];
            uint32_t v = 0;
            for (int s = 0; s < 24; s += 8)
                v |= (uint32_t)lroundf((float)((p >> s) & 255) * (1.0f - a) + (float)((rgb >> s) & 255) * a) << s;
            p = v;
        }
}

static HFONT font(float size, int weight)
{
    return CreateFontW(-U(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static int text_w(Canvas& c, HFONT f, const std::wstring& s)
{
    SelectObject(c.dc, f);
    SIZE z = { 0, 0 };
    GetTextExtentPoint32W(c.dc, s.c_str(), (int)s.size(), &z);
    return z.cx;
}

static void text(Canvas& c, HFONT f, const std::wstring& s, RECT r, uint32_t rgb, UINT how)
{
    SelectObject(c.dc, f);
    SetBkMode(c.dc, TRANSPARENT);
    SetTextColor(c.dc, RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255));
    DrawTextW(c.dc, s.c_str(), (int)s.size(), &r, how | DT_NOPREFIX);
}

/* A picture into the box r, averaged down to it; faded when the trophy is not won. */
static void picture(Canvas& c, const RECT& r, const unsigned char* rgba, int iw, int ih, float strength)
{
    GdiFlush();
    const int w = r.right - r.left, h = r.bottom - r.top;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int x0 = x * iw / w, x1 = (x + 1) * iw / w, y0 = y * ih / h, y1 = (y + 1) * ih / h;
            float sum[4] = { 0, 0, 0, 0 };
            int n = 0;
            for (int v = y0; v < y1 || v == y0; v++)
                for (int u = x0; u < x1 || u == x0; u++, n++) {
                    const unsigned char* p = rgba + ((size_t)v * iw + u) * 4;
                    for (int s = 0; s < 3; s++) sum[s] += (float)p[s] * (float)p[3] / 255.0f;
                    sum[3] += (float)p[3] / 255.0f;
                }
            uint32_t& d = c.px[(size_t)(r.top + y) * c.w + r.left + x];
            uint32_t v = 0;
            for (int s = 0; s < 3; s++) {
                const float k = strength / (float)n, was = (float)((d >> (16 - 8 * s)) & 255);
                v |= (uint32_t)lroundf(was * (1.0f - sum[3] * k) + sum[s] * k) << (16 - 8 * s);
            }
            d = v;
        }
}

static void paint_trophies(Canvas& c, HFONT fr, HFONT fb, HFONT fs)
{
    const UINT one = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
    const int m = U(24), w = c.w;
    if (!s_set_read) {
        origins_trophies_read(s_set, &s_trophies);
        s_set_read = 1;
    }
    const Trophies& t = s_trophies;
    int& row = s_row[OPT_TROPHIES];
    if (row > t.set.count) row = 0;
    static const char* const grades[] = { "", "Platinum", "Gold", "Silver", "Bronze" };
    static const uint32_t colours[] = { C_TEXT, 0xB9D3E8, 0xFFCC6A, 0xC9CDD4, 0xD08A5A };

    const int shown = 9;   /* rows under the game's */
    int first = row - 1 - shown / 2;
    if (first > t.set.count - shown) first = t.set.count - shown;
    if (first < 0) first = 0;
    for (int i = -1; i < shown && first + i < t.set.count; i++) {
        const int id = first + i, chosen = i < 0 ? !row : row == id + 1;
        const int y0 = U(94 + 36.0f * (float)(i + 1)), y1 = y0 + U(34);
        if (chosen) box(c, { m - U(10), y0, w - m + U(10), y1 }, C_ROW, 6.0f * s_u);
        if (i < 0) {
            wchar_t n[32];
            swprintf(n, 32, L"%d / %d", t.won_n, t.set.count);
            const std::wstring name = s_set == TROPHIES_GOS ? L"Ghost of Sparta" : L"Chains of Olympus";
            text(c, fb, L"\u2039", { m, y0, m + U(16), y1 }, s_set ? C_GOLD : C_DIM, DT_SINGLELINE | DT_VCENTER);
            text(c, fb, name, { m + U(16), y0, w - m, y1 }, chosen ? C_GOLD : C_TEXT, one);
            text(c, fb, L"\u203A", { m + U(24) + text_w(c, fb, name), y0, w - m, y1 },
                 s_set + 1 < TROPHY_SETS ? C_GOLD : C_DIM, DT_SINGLELINE | DT_VCENTER);
            text(c, fb, n, { m, y0, w - m, y1 }, C_TEXT, one | DT_RIGHT);
            continue;
        }
        const PS3TrophyEntry& e = t.set.t[id];
        const int won = t.won[id], g = e.grade >= 1 && e.grade <= 4 ? e.grade : 0;
        box(c, { m, y0 + U(12), m + U(10), y0 + U(22) }, won ? colours[g] : C_LINE, 5.0f * s_u);
        text(c, fb, wide(T(grades[g])), { m, y0, w - m, y1 }, won ? colours[g] : C_DIM, one | DT_RIGHT);
        text(c, fr, wide(e.hidden && !won ? T("Hidden trophy") : e.name), { m + U(22), y0, w - m - U(90), y1 },
             won ? C_TEXT : C_MUTED, one);
    }

    std::wstring d;
    int left = m;
    if (!t.set.count) {
        d = wide(T("The game's trophy list could not be read."));
    } else if (!row) {
        d = wide(T("Left and right switch between the two games. Up and down go through the trophies."));
    } else {
        const int id = row - 1, won = t.won[id];
        const PS3TrophyEntry& e = t.set.t[id];
        if (e.hidden && !won) {
            d = wide(T("What it takes is shown once it is earned."));
        } else {
            int iw = 0, ih = 0;
            if (unsigned char* icon = origins_trophy_icon(t.set.path, id, &iw, &ih)) {
                picture(c, { m, U(470), m + U(88), U(558) }, icon, iw, ih, won ? 1.0f : 0.35f);
                origins_trophy_icon_free(icon);
                left = m + U(102);
            }
            d = wide(e.detail);
            const time_t when = (time_t)t.when[id];
            struct tm tm;
            if (won && when && !localtime_s(&tm, &when)) {
                wchar_t b[32];
                wcsftime(b, 32, L"%Y-%m-%d %H:%M", &tm);
                d += L"\r\n" + wide(T("Earned")) + L" " + b;
            }
        }
    }
    text(c, fs, d, { left, U(468), w - m, U(574) }, C_MUTED, DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
}

static void paint(Canvas& c)
{
    const u32 vh = rsx_d3d12_backend_view_height();
    if (!vh) return;
    s_u = (float)vh / 720.0f;
    if (s_u < 0.75f) s_u = 0.75f;
    if (s_u > 1.8f) s_u = 1.8f;
    s_u *= (float)FINE;
    const int w = U(500) & ~(FINE - 1), h = U(612) & ~(FINE - 1);
    if (w != c.w || h != c.h) {
        if (c.bmp) { DeleteDC(c.dc); DeleteObject(c.bmp); }
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        c.dc = CreateCompatibleDC(NULL);
        c.bmp = CreateDIBSection(c.dc, &bi, DIB_RGB_COLORS, (void**)&c.px, NULL, 0);
        if (!c.bmp) { DeleteDC(c.dc); c.w = c.h = 0; return; }
        SelectObject(c.dc, c.bmp);
        c.w = w;
        c.h = h;
        c.out.resize((size_t)(w / FINE) * (h / FINE));
    }
    for (int i = 0; i < w * h; i++) c.px[i] = C_BG;

    HFONT ft = font(19, FW_SEMIBOLD), fr = font(15, FW_NORMAL), fb = font(15, FW_SEMIBOLD), fs = font(12.5f, FW_NORMAL);
    const HGDIOBJ was = SelectObject(c.dc, fr);
    const int m = U(24);
    const UINT one = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;

    EnterCriticalSection(&s_lock);
    text(c, ft, L"Origins-R", { m, U(14), w - m, U(44) }, C_GOLD, one);
    text(c, fs, L"L1  R1    PgUp  PgDn", { m, U(14), w - m, U(44) }, C_DIM, one | DT_RIGHT);

    int x = m;
    for (int t = 0; t < OPT_TABS; t++) {
        const std::wstring s = wide(T(origins_option_tab(t)));
        const int tw = text_w(c, fb, s);
        text(c, fb, s, { x, U(50), x + tw + 4, U(76) }, t == s_tab ? C_TEXT : C_DIM, DT_SINGLELINE | DT_VCENTER);
        if (t == s_tab) box(c, { x, U(78), x + tw, U(81) }, C_GOLD, s_u);
        x += tw + U(26);
    }
    box(c, { m, U(84), w - m, U(85) }, C_LINE, 0);

    const Option* r[MAX_ROWS];
    const int n = rows(s_tab, r);
    if (n && s_row[s_tab] >= n) s_row[s_tab] = n - 1;
    const Option* on = NULL;
    for (int i = 0; i < n; i++) {
        const Option& o = *r[i];
        const int chosen = i == s_row[s_tab];
        const float step = n > 10 ? 365.0f / (float)n : 33.5f;   /* they end above the line */
        const int y0 = U(93 + step * (float)i), y1 = y0 + U(step - 1.5f);
        if (chosen) {
            on = &o;
            box(c, { m - U(10), y0, w - m + U(10), y1 }, C_ROW, 6.0f * s_u);
        }
        const int v = value_of(o);
        const std::wstring vs = wide(v < 0 ? ps3_settings_str(o.section, o.key, NULL, o.def)
                                           : T(origins_option_name(o, v)));
        const int last = o.n - 1;
        const int arrow = U(16), vw = text_w(c, fb, vs);
        int right = w - m;
        if (chosen) {
            text(c, fb, L"\u203A", { right - arrow, y0, right, y1 }, v < last ? C_GOLD : C_DIM, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
            text(c, fb, L"\u2039", { right - 2 * arrow - vw, y0, right - arrow - vw, y1 }, v > 0 ? C_GOLD : C_DIM, DT_SINGLELINE | DT_VCENTER);
        }
        right -= arrow;
        text(c, fb, vs, { right - vw - 2, y0, right, y1 }, chosen ? C_GOLD : C_TEXT, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        text(c, fr, wide(T(o.label)), { m, y0, right - vw - arrow, y1 }, C_TEXT, one);
    }

    box(c, { m, U(460), w - m, U(461) }, C_LINE, 0);
    if (s_tab == OPT_TROPHIES) paint_trophies(c, fr, fb, fs);
    if (on) {
        std::wstring d = wide(T(on->desc));
        if (on->next_start || scaling_waits(*on)) d += L"\r\n" + wide(T("Takes effect the next time a game starts."));
        text(c, fs, d, { m, U(468), w - m, U(574) }, C_MUTED, DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
    }
    text(c, fs, wide(T("Changes are kept. F1, Esc or L3 held goes back to the game.")), { m, U(580), w - m, U(604) }, C_DIM, one);
    LeaveCriticalSection(&s_lock);

    GdiFlush();
    const int ow = w / FINE, oh = h / FINE;
    const RECT all = { 0, 0, ow, oh };
    for (int y = 0; y < oh; y++)
        for (int q = 0; q < ow; q++) {
            uint32_t sum[3] = { 0, 0, 0 };
            for (int k = 0; k < FINE * FINE; k++) {
                const uint32_t p = c.px[(size_t)(y * FINE + k / FINE) * w + q * FINE + k % FINE];
                for (int s = 0; s < 3; s++) sum[s] += (p >> (16 - 8 * s)) & 255;
            }
            const float a = cover(q, y, all, 12.0f * s_u / (float)FINE) * 0.94f, k = a / (float)(FINE * FINE);
            c.out[(size_t)y * ow + q] = (uint32_t)(a * 255.0f + 0.5f) << 24 | (uint32_t)((float)sum[2] * k) << 16 |
                                        (uint32_t)((float)sum[1] * k) << 8 | (uint32_t)((float)sum[0] * k);
        }
    rsx_d3d12_backend_panel(c.out.data(), (u32)ow, (u32)oh);
    SelectObject(c.dc, was);
    DeleteObject(ft); DeleteObject(fr); DeleteObject(fb); DeleteObject(fs);
}

static void keep(int now)
{
    EnterCriticalSection(&s_lock);
    const int save = s_dirty && (now || GetTickCount64() - s_dirty >= 1500);
    if (save) s_dirty = 0;
    if (save && ps3_settings_keep() != 0)
        fprintf(stderr, "[menu] the settings file could not be written: the changes last until the game closes\n");
    LeaveCriticalSection(&s_lock);
}

void origins_menu_quit(void) { if (s_enabled) keep(1); }

static DWORD WINAPI painter(LPVOID)
{
    Canvas c;
    int shown = 0;
    u32 vh = 0;
    for (;;) {
        const DWORD why = WaitForSingleObject(s_wake, s_open || s_dirty ? 300 : INFINITE);
        const u32 now_vh = rsx_d3d12_backend_view_height();
        if (s_open && (why == WAIT_OBJECT_0 || now_vh != vh)) {
            vh = now_vh;
            paint(c);
            shown = 1;
        }
        if (!s_open && shown) {
            rsx_d3d12_backend_panel(NULL, 0, 0);
            shown = 0;
        }
        keep(!s_open);
    }
}

void origins_menu_text(const char* en, char* out, size_t cap)
{
    EnterCriticalSection(&s_lock);
    snprintf(out, cap, "%s", T(en));
    LeaveCriticalSection(&s_lock);
}

void origins_menu_start(int program)
{
    InitializeCriticalSection(&s_lock);
    i18n_set(ps3_settings_str("system", "menu_language", "ORIGINS_LANG", "auto"));
    s_enabled = ps3_settings_bool("system", "game_menu", "ORIGINS_GAME_MENU", 1);
    if (!s_enabled) return;
    s_set = program == 2 ? TROPHIES_GOS : TROPHIES_COO;
    s_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE h = s_wake ? CreateThread(NULL, 0, painter, NULL, 0, NULL) : NULL;
    if (!h) { s_enabled = 0; return; }
    CloseHandle(h);
    ps3_pad_set_filter(menu_pad);
    rsx_d3d12_backend_key_hook(menu_key);
    fprintf(stderr, "[menu] over the game: F1, or L3 held\n");
}

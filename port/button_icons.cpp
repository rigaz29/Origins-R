/*
 * The buttons the games show, as those of what is played with: Xbox's, Nintendo's or the keyboard's keys in place of the
 * PlayStation ones they have. After Ascension-R's port/button_icons.cpp.
 *
 * Eleven textures hold every button of both games, the same in each language (found in the disc's pack files,
 * 2026-12-26). They are known by their ids (libs/video/rsx_tex_replace.h) and get a picture made over the game's own: each
 * button's box is emptied and the other one drawn there, at twice the size. Drawn here with Windows' GDI+; no picture of
 * anybody's is in the tree. The power up screens' L1 and R1 are letters in a text, which is changed in the game's memory.
 *
 * input.button_icons: auto (the default) follows the controller or keyboard last used, while the game runs; playstation,
 * xbox, nintendo or keyboard stay with one. ORIGINS_BUTTON_ICONS does the same for one run, and cycle there goes through all
 * four. A button goes by its place on the controller: Cross, the bottom one, is A on Xbox's and B on Nintendo's. What has no
 * maker's letter on it stays the games' own on a controller: the sticks and the D-pad.
 */
#include <windows.h>
#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>
#include <atomic>
#include <math.h>
#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>
#include "libs/input/cellPad.h"
#include "libs/video/rsx_d3d12_backend.h"
#include "libs/video/rsx_tex_replace.h"
#include "ps3emu/ps3_settings.h"

#pragma comment(lib, "gdiplus.lib")

extern "C" uint8_t* vm_base;

namespace gp = Gdiplus;

namespace {

enum Set { OWN, XBOX, NINTENDO, KEYBOARD, SETS };
enum Btn { TRIANGLE, SQUARE, CROSS, CIRCLE, L1, R1, SELECT, START, UP, DOWN, LEFT, RIGHT, LSTICK, RSTICK };
/* TEXT: among the letters of a line. BIG: a quick time event's sign, alone on the screen. PLATE: its shoulder button. */
enum Look { TEXT, BIG, PLATE };

struct Cell { Btn btn; Look look; short x, y, w, h; };   /* in the texture upright: the games keep it upside down */
struct Sheet { u64 id; u32 w, h; int n; Cell cell[13]; };

const Sheet k_sheets[] = {
    { 0x015bc1426844b864ull, 256, 256, 8,   /* Chains of Olympus: the buttons in texts */
      { { LSTICK, TEXT, 89, 0, 68, 72 }, { CROSS, TEXT, 158, 0, 58, 57 }, { TRIANGLE, TEXT, 0, 85, 58, 57 },
        { SQUARE, TEXT, 59, 85, 58, 57 }, { CIRCLE, TEXT, 118, 85, 58, 57 }, { R1, TEXT, 0, 143, 105, 51 },
        { L1, TEXT, 106, 143, 105, 51 }, { START, TEXT, 0, 195, 58, 38 } } },
    { 0x20baf50470d6e202ull, 256, 256, 12,   /* Ghost of Sparta: the same */
      { { LEFT, TEXT, 0, 0, 70, 72 }, { LSTICK, TEXT, 72, 0, 68, 72 }, { UP, TEXT, 141, 0, 70, 72 },
        { RIGHT, TEXT, 0, 73, 71, 71 }, { CROSS, TEXT, 72, 73, 58, 57 }, { TRIANGLE, TEXT, 131, 73, 58, 57 },
        { SQUARE, TEXT, 190, 73, 58, 57 }, { CIRCLE, TEXT, 0, 145, 58, 57 }, { R1, TEXT, 59, 145, 105, 51 },
        { L1, TEXT, 0, 203, 105, 51 }, { SELECT, TEXT, 110, 207, 56, 34 }, { START, TEXT, 172, 203, 58, 38 } } },
    { 0x498a081f22a0348cull, 128, 128, 1, { { RSTICK, TEXT, 0, 0, 68, 74 } } },
    { 0x98bba0dca2b00402ull, 128, 128, 1, { { DOWN, TEXT, 0, 0, 70, 71 } } },
    { 0xa476762e0be8e2a8ull, 128, 256, 2, { { RSTICK, TEXT, 0, 0, 68, 75 }, { DOWN, TEXT, 0, 77, 70, 71 } } },
    { 0xc8f686a229e075d7ull, 256, 128, 1, { { L1, PLATE, 13, 2, 230, 122 } } },
    { 0xf450d1d00e8b3546ull, 256, 128, 1, { { R1, PLATE, 13, 2, 230, 122 } } },
    { 0x4f0340e1afa87c11ull, 256, 256, 1, { { TRIANGLE, BIG, 28, 28, 200, 200 } } },
    { 0x1ef6693a85cf9358ull, 256, 256, 1, { { CIRCLE, BIG, 28, 28, 200, 200 } } },
    { 0xbb8b2e1fd3d5c52dull, 256, 256, 1, { { SQUARE, BIG, 28, 28, 200, 200 } } },
    { 0xaf44b59d3a4fa1e0ull, 256, 256, 1, { { CROSS, BIG, 28, 28, 200, 200 } } },
};
const int SHEETS = (int)(sizeof k_sheets / sizeof k_sheets[0]);

int sheet_of(u64 id)
{
    for (int i = 0; i < SHEETS; i++) if (k_sheets[i].id == id) return i;
    return -1;
}

/* ---- labels ---- */

/* A key's name short enough for a key's top. */
std::wstring key_label(int vk)
{
    static const struct { const char* name; const wchar_t* s; } k[] = {
        { "LShift", L"Shift" }, { "RShift", L"Shift" }, { "LCtrl", L"Ctrl" }, { "RCtrl", L"Ctrl" },
        { "Backspace", L"Bksp" }, { "Escape", L"Esc" }, { "Insert", L"Ins" }, { "Delete", L"Del" },
        { "PageUp", L"PgUp" }, { "PageDown", L"PgDn" }, { "NumPlus", L"Num+" }, { "NumMinus", L"Num-" },
        { "NumMultiply", L"Num*" }, { "NumDivide", L"Num/" }, { "NumDot", L"Num." }, { "Comma", L"," },
        { "Period", L"." }, { "Minus", L"-" }, { "Equals", L"=" }, { "Semicolon", L";" }, { "Slash", L"/" },
        { "Grave", L"`" }, { "LBracket", L"[" }, { "Backslash", L"\\" }, { "RBracket", L"]" }, { "Quote", L"'" },
        { "MouseLeft", L"LMB" }, { "MouseRight", L"RMB" }, { "MouseMiddle", L"MMB" },
    };
    const char* n = vk ? ps3_pad_key_name(vk) : NULL;
    if (!n) return L"";
    for (const auto& e : k) if (!strcmp(e.name, n)) return e.s;
    return std::wstring(n, n + strlen(n));
}

std::string utf8(const std::wstring& w)
{
    char b[32] = "";
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof b, NULL, NULL);
    return b;
}

bool arrow(int vk) { return vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT; }

struct Label {
    std::wstring text;
    const wchar_t* font = L"Segoe UI";
    int vk = 0;                               /* the keyboard's: an arrow key and a mouse button are drawn, not written */
    gp::Color color{ 238, 238, 238 };
};

Label key_of(const char* line)
{
    Label l;
    l.vk = ps3_pad_key_of(line);
    l.text = key_label(l.vk);
    return l;
}

/* Empty: a button with no letter here (the game's own stays), or on no key. */
Label label_of(int set, Btn b)
{
    static const char* const line[] = { "triangle", "square", "cross", "circle", "l1", "r1", "select", "start", "up", "down",
                                        "left", "right" };
    static const wchar_t* const xbox[] = { L"Y", L"X", L"A", L"B", L"LB", L"RB" };
    static const wchar_t* const nin[] = { L"X", L"Y", L"B", L"A", L"L", L"R" };
    static const gp::Color col[] = { gp::Color(246, 192, 28), gp::Color(64, 146, 236), gp::Color(110, 200, 66),
                                     gp::Color(236, 66, 58) };
    if (set == KEYBOARD) return b <= RIGHT ? key_of(line[b]) : Label();
    Label l;
    if (b <= R1) l.text = set == XBOX ? xbox[b] : nin[b];
    if (set == XBOX && b <= CIRCLE) l.color = col[b];
    return l;
}

/* ---- drawing ---- */

typedef std::unique_ptr<gp::GraphicsPath> Path;

Path rounded(float x, float y, float w, float h, float r)
{
    Path p(new gp::GraphicsPath);
    const float d = r * 2;
    p->AddArc(x, y, d, d, 180, 90);
    p->AddArc(x + w - d, y, d, d, 270, 90);
    p->AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p->AddArc(x, y + h - d, d, d, 90, 90);
    p->CloseFigure();
    return p;
}

/* The body every button has, as the games': a dark slate blue, lighter at the top, a near-black rim. */
void body(gp::Graphics& g, const gp::GraphicsPath& p, float rim)
{
    gp::RectF b;
    p.GetBounds(&b);
    b.Inflate(1, 1);
    gp::LinearGradientBrush fill(b, gp::Color(72, 75, 98), gp::Color(34, 36, 54), gp::LinearGradientModeVertical);
    g.FillPath(&fill, &p);
    gp::Pen pen(gp::Color(14, 14, 26), rim);
    g.DrawPath(&pen, &p);
}

void disc(gp::Graphics& g, float cx, float cy, float r)
{
    gp::GraphicsPath p;
    p.AddEllipse(cx - r, cy - r, r * 2, r * 2);
    body(g, p, r * 0.07f);
    gp::Pen light(gp::Color(110, 190, 196, 220), r * 0.05f);
    g.DrawArc(&light, cx - r * 0.88f, cy - r * 0.88f, r * 1.76f, r * 1.76f, 205, 110);
}

/* A label's outline, centred on (cx, cy): a letter or a sign at height size, a word made to fit w. */
Path outline(const Label& l, float cx, float cy, float w, float size)
{
    Path p(new gp::GraphicsPath);
    gp::Matrix m;
    m.Translate(cx, cy);
    if (arrow(l.vk)) {
        const float a = size * 0.36f, s = size * 0.13f;
        const gp::PointF up[] = { { 0, -a }, { a, 0 }, { s, 0 }, { s, a }, { -s, a }, { -s, 0 }, { -a, 0 } };
        p->AddPolygon(up, 7);
        m.Rotate(l.vk == VK_UP ? 0.f : l.vk == VK_RIGHT ? 90.f : l.vk == VK_DOWN ? 180.f : 270.f);
        p->Transform(&m);
        return p;
    }
    if (l.text.empty()) return p;
    gp::FontFamily segoe(l.font);
    const gp::FontFamily* f = segoe.IsAvailable() ? &segoe : gp::FontFamily::GenericSansSerif();
    p->AddString(l.text.c_str(), (INT)l.text.size(), f, gp::FontStyleBold, size, gp::PointF(0, 0),
                 gp::StringFormat::GenericTypographic());
    gp::RectF b;
    p->GetBounds(&b);
    float k = b.Width > w ? w / b.Width : 1.f;
    if (l.text[0] >= 0x2100) k = size * 0.86f / max(b.Width, b.Height);   /* a sign is small in its font */
    /* A small sign (a comma, a minus) keeps its place in the line; everything else is centred by its own bounds. */
    const bool sign = l.text.size() == 1 && l.text[0] < 0x80 && !iswalnum(l.text[0]);
    m.Scale(k, k);
    m.Translate(-(b.X + b.Width / 2), -(sign ? size * 0.72f : b.Y + b.Height / 2));
    p->Transform(&m);
    return p;
}

void letter(gp::Graphics& g, const gp::GraphicsPath& p, gp::Color color, float size)
{
    gp::Pen edge(gp::Color(210, 0, 0, 0), size * 0.09f);
    edge.SetLineJoin(gp::LineJoinRound);
    g.DrawPath(&edge, &p);
    gp::SolidBrush fill(color);
    g.FillPath(&fill, &p);
}

/* A mouse with the button to press lit, h high around (cx, cy). */
bool mouse(gp::Graphics& g, int vk, float cx, float cy, float h)
{
    if (vk != VK_LBUTTON && vk != VK_RBUTTON && vk != VK_MBUTTON) return false;
    const float w = h * 0.68f, x = cx - w / 2, y = cy - h / 2;
    Path p = rounded(x, y, w, h, w * 0.46f);
    body(g, *p, h * 0.03f);
    gp::SolidBrush on(gp::Color(238, 238, 238)), off(gp::Color(26, 27, 40));
    if (vk != VK_MBUTTON) {
        gp::Region half(gp::RectF(vk == VK_LBUTTON ? x : cx, y, w / 2, h * 0.42f));
        half.Intersect(p.get());
        g.FillRegion(&on, &half);
    }
    gp::Pen line(gp::Color(156, 158, 176), h * 0.03f);
    g.DrawLine(&line, x, y + h * 0.42f, x + w, y + h * 0.42f);
    g.DrawLine(&line, cx, y, cx, y + h * 0.42f);
    Path wheel = rounded(cx - h * 0.05f, y + h * 0.12f, h * 0.1f, h * 0.2f, h * 0.048f);
    g.FillPath(vk == VK_MBUTTON ? &on : &off, wheel.get());
    g.DrawPath(&line, wheel.get());
    g.DrawPath(&line, p.get());
    return true;
}

/* A key, its label on the raised top. */
void key(gp::Graphics& g, const Label& l, float x, float y, float w, float h)
{
    body(g, *rounded(x, y, w, h, h * 0.18f), h * 0.04f);
    const float m = h * 0.09f;
    Path top = rounded(x + m, y + m * 0.6f, w - 2 * m, h - m * 2.4f, h * 0.13f);
    gp::RectF b;
    top->GetBounds(&b);
    b.Inflate(1, 1);
    gp::LinearGradientBrush fill(b, gp::Color(98, 101, 128), gp::Color(54, 57, 80), gp::LinearGradientModeVertical);
    g.FillPath(&fill, top.get());
    const float size = h * 0.66f;
    letter(g, *outline(l, x + w / 2, y + h * 0.44f, w - 2.6f * m, size), l.color, size);
}

/* The sign of a key whose word would be too small to read in a line of text; NULL: none. */
const wchar_t* key_sign(int vk)
{
    switch (vk) {
    case VK_RETURN: return L"\u21B5";
    case VK_TAB: return L"\u21E5";
    case VK_BACK: return L"\u232B";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return L"\u21E7";
    }
    return NULL;
}

/* A key or the mouse in w x h: a word's key as wide as it goes. */
void key_in(gp::Graphics& g, Label l, float w, float h, Look look)
{
    if (mouse(g, l.vk, w / 2, h / 2, h * 0.96f)) return;
    if (look == TEXT && w < h * 1.7f) {
        if (l.vk == VK_SPACE) {
            const float kh = min(h * 0.9f, w * 0.62f), y = (h - kh) / 2, a = w * 0.24f, b = kh * 0.2f, cy = y + kh * 0.4f;
            l.text.clear();
            key(g, l, w * 0.015f, y, w * 0.97f, kh);
            const gp::PointF bar[] = { { w / 2 - a, cy }, { w / 2 - a, cy + b }, { w / 2 + a, cy + b }, { w / 2 + a, cy } };
            gp::Pen edge(gp::Color(210, 0, 0, 0), kh * 0.2f), line(l.color, kh * 0.11f);
            g.DrawLines(&edge, bar, 4);
            g.DrawLines(&line, bar, 4);
            return;
        }
        gp::FontFamily f(L"Segoe UI Symbol");
        if (const wchar_t* s = f.IsAvailable() ? key_sign(l.vk) : NULL) { l.text = s; l.font = L"Segoe UI Symbol"; }
    }
    const bool word = l.text.size() > 1 && !arrow(l.vk);
    const float kh = !word ? min(w, h) * 0.92f : min(h * 0.94f, w * 0.68f), kw = word ? w * 0.97f : kh;
    key(g, l, (w - kw) / 2, (h - kh) / 2, kw, kh);
}

/* View and Menu, minus and plus: signs, in a pill w x h. */
void small_button(gp::Graphics& g, int set, Btn b, float w, float h)
{
    const gp::Color white(236, 236, 236);
    gp::SolidBrush on(white);
    if (set == NINTENDO) {
        disc(g, w / 2, h / 2, h * 0.47f);
        const float a = h * 0.24f, t = h * 0.055f;
        g.FillRectangle(&on, w / 2 - a, h / 2 - t, a * 2, t * 2);
        if (b == START) g.FillRectangle(&on, w / 2 - t, h / 2 - a, t * 2, a * 2);
        return;
    }
    body(g, *rounded(2, 2, w - 4, h - 4, (h - 4) * 0.499f), h * 0.045f);
    if (b == START) {
        for (int i = -1; i <= 1; i++)
            g.FillRectangle(&on, w / 2 - h * 0.27f, h / 2 + i * h * 0.17f - h * 0.04f, h * 0.54f, h * 0.08f);
        return;
    }
    gp::Pen pen(white, h * 0.078f);
    pen.SetLineJoin(gp::LineJoinRound);
    const float s = h * 0.36f, x = w / 2 - s * 0.72f, y = h / 2 - s * 0.72f;
    g.DrawRectangle(&pen, x, y, s, s);
    g.FillRectangle(&on, x + s * 0.44f, y + s * 0.44f, s, s);
}

/* A big sign in its colour, with the bevel and the soft shadow the games' four have. */
void big_letter(gp::Graphics& g, const Label& l, float w, float h)
{
    const float size = l.text.size() > 1 ? h * 0.5f : h * 0.94f;
    Path p = outline(l, w / 2, h / 2, w * 0.86f, size);
    for (int i = 6; i > 0; i--) {
        gp::Pen shade(gp::Color(34, 0, 0, 0), size * 0.035f * (float)i);
        shade.SetLineJoin(gp::LineJoinRound);
        g.DrawPath(&shade, p.get());
    }
    const gp::Color c = l.color;
    auto mix = [&](int to, float k) {
        return gp::Color((BYTE)(c.GetR() + (to - c.GetR()) * k), (BYTE)(c.GetG() + (to - c.GetG()) * k), (BYTE)(c.GetB() + (to - c.GetB()) * k));
    };
    gp::RectF b;
    p->GetBounds(&b);
    b.Inflate(2, 2);
    gp::LinearGradientBrush rim(b, mix(255, 0.45f), mix(0, 0.5f), gp::LinearGradientModeForwardDiagonal);
    gp::Pen bevel(&rim, size * 0.045f);
    bevel.SetLineJoin(gp::LineJoinRound);
    gp::LinearGradientBrush fill(b, mix(255, 0.12f), mix(0, 0.18f), gp::LinearGradientModeVertical);
    g.FillPath(&fill, p.get());
    g.DrawPath(&bevel, p.get());
}

/* The stone plate with a light metal rim a quick time event's shoulder button is on. */
void plate(gp::Graphics& g, const Label& l, float w, float h)
{
    Path edge = rounded(2, 2, w - 4, h - 4, h * 0.13f), rim = rounded(h * 0.06f, h * 0.06f, w - h * 0.12f, h * 0.88f, h * 0.1f);
    Path in = rounded(h * 0.11f, h * 0.11f, w - h * 0.22f, h * 0.78f, h * 0.06f);
    gp::SolidBrush black(gp::Color(12, 12, 10));
    g.FillPath(&black, edge.get());
    gp::RectF all(0, 0, w, h);
    gp::LinearGradientBrush metal(all, gp::Color(236, 236, 228), gp::Color(128, 128, 120), gp::LinearGradientModeVertical);
    g.FillPath(&metal, rim.get());
    gp::LinearGradientBrush stone(all, gp::Color(70, 70, 62), gp::Color(32, 32, 28), gp::LinearGradientModeVertical);
    g.FillPath(&stone, in.get());
    if (mouse(g, l.vk, w / 2, h / 2, h * 0.7f)) return;
    const float size = h * 0.62f;
    letter(g, *outline(l, w / 2, h / 2, w * 0.76f, size), l.color, size);
}

/* The stick's four keys, as they are on a keyboard. */
bool stick_keys(gp::Graphics& g, Btn b, float w, float h)
{
    static const struct { const char* name; float x, y; } at[4] = {
        { "up", 1, 0 }, { "left", 0, 1 }, { "down", 1, 1 }, { "right", 2, 1 } };
    const std::string side = b == LSTICK ? "lstick_" : "rstick_";
    Label l[4];
    for (int i = 0; i < 4; i++) if ((l[i] = key_of((side + at[i].name).c_str())).text.empty()) return false;
    const float s = w / 3;
    for (int i = 0; i < 4; i++) key(g, l[i], at[i].x * s + 1, h / 2 + (at[i].y - 1) * s + 1, s - 2, s - 2);
    return true;
}

/* One button in w x h at the origin. False, and nothing drawn: the game's own stays. */
bool draw(gp::Graphics& g, int set, const Cell& c, float w, float h)
{
    if (c.btn == LSTICK || c.btn == RSTICK) return set == KEYBOARD && stick_keys(g, c.btn, w, h);
    if (set != KEYBOARD && (c.btn == SELECT || c.btn == START)) { small_button(g, set, c.btn, w, h); return true; }
    const Label l = label_of(set, c.btn);
    if (l.text.empty()) return false;
    if (c.look == PLATE) plate(g, l, w, h);
    else if (c.look == BIG && set == KEYBOARD) key_in(g, l, w, h, BIG);
    else if (c.look == BIG) big_letter(g, l, w, h);
    else if (set == KEYBOARD) key_in(g, l, w, h, TEXT);
    else if (c.btn <= CIRCLE) {
        disc(g, w / 2, h / 2, min(w, h) * 0.48f);
        letter(g, *outline(l, w / 2, h * 0.505f, w * 0.7f, h * 0.66f), l.color, h * 0.66f);
    } else {
        body(g, *rounded(2, 2, w - 4, h - 4, h * 0.12f), h * 0.05f);
        letter(g, *outline(l, w / 2, h / 2, w * 0.8f, h * 0.62f), l.color, h * 0.62f);
    }
    return true;
}

/* ---- the pictures ---- */

struct Layer {   /* a sheet's buttons in one set */
    std::unique_ptr<gp::Bitmap> bmp;   /* upright, twice the size */
    bool drawn[13] = {};
    std::vector<u8> out;               /* over the game's own, once it was asked for: rows as the game has them */
};
struct State {
    Layer layer[SETS][SHEETS];
    std::atomic<int> now{ OWN };
    std::atomic<bool> ready{ false };
};
State& st(void)
{
    static State* s = new State;   /* the watching thread outlives main's statics */
    return *s;
}

void smooth(gp::Graphics& g)
{
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality);
    g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic);
}

bool draw_all(void)
{
    gp::GdiplusStartupInput in;
    ULONG_PTR tok = 0;
    if (gp::GdiplusStartup(&tok, &in, NULL) != gp::Ok) return false;   /* stays started: picture() */
    for (int set = XBOX; set < SETS; set++)
        for (int i = 0; i < SHEETS; i++) {
            const Sheet& s = k_sheets[i];
            Layer& l = st().layer[set][i];
            l.bmp.reset(new gp::Bitmap((INT)s.w * 2, (INT)s.h * 2, PixelFormat32bppARGB));
            gp::Graphics g(l.bmp.get());
            smooth(g);
            for (int c = 0; c < s.n; c++) {
                const Cell& a = s.cell[c];
                g.ResetTransform();
                g.TranslateTransform(a.x * 2.f, a.y * 2.f);
                l.drawn[c] = draw(g, set, a, a.w * 2.f, a.h * 2.f);
            }
        }
    st().ready = true;
    return true;
}

/* rows top down in memory, upside down as the games keep them, to and from an upright bitmap */
void to_bitmap(gp::Bitmap& b, const u8* src)
{
    const UINT w = b.GetWidth(), h = b.GetHeight();
    gp::Rect r(0, 0, (INT)w, (INT)h);
    gp::BitmapData d;
    if (b.LockBits(&r, gp::ImageLockModeWrite, PixelFormat32bppARGB, &d) != gp::Ok) return;
    for (UINT y = 0; y < h; y++) {
        u8* t = (u8*)d.Scan0 + (ptrdiff_t)y * d.Stride;
        const u8* s = src + (size_t)(h - 1 - y) * w * 4;
        for (UINT x = 0; x < w; x++, s += 4, t += 4) { t[0] = s[2]; t[1] = s[1]; t[2] = s[0]; t[3] = s[3]; }
    }
    b.UnlockBits(&d);
}

void from_bitmap(gp::Bitmap& b, std::vector<u8>* out)
{
    const UINT w = b.GetWidth(), h = b.GetHeight();
    gp::Rect r(0, 0, (INT)w, (INT)h);
    gp::BitmapData d;
    if (b.LockBits(&r, gp::ImageLockModeRead, PixelFormat32bppARGB, &d) != gp::Ok) return;
    out->resize((size_t)w * h * 4);
    for (UINT y = 0; y < h; y++) {
        const u8* s = (const u8*)d.Scan0 + (ptrdiff_t)y * d.Stride;
        u8* t = out->data() + (size_t)(h - 1 - y) * w * 4;
        for (UINT x = 0; x < w; x++, s += 4, t += 4) { t[0] = s[2]; t[1] = s[1]; t[2] = s[0]; t[3] = s[3]; }
    }
    b.UnlockBits(&d);
}

/* ---- the backend's hooks ---- */

int has_hook(u64 id)
{
    const int i = sheet_of(id), set = st().now;
    if (i < 0 || set == OWN || !st().ready) return 0;
    for (bool d : st().layer[set][i].drawn) if (d) return 2;
    return 0;
}

int picture_hook(u64 id, u32 w, u32 h, const u8* base, rsx_tex_picture* out)
{
    const int i = sheet_of(id), set = st().now;
    if (i < 0 || set == OWN || !base || !st().ready || w != k_sheets[i].w || h != k_sheets[i].h) return 0;
    Layer& l = st().layer[set][i];
    if (l.out.empty()) {
        gp::Bitmap own((INT)w, (INT)h, PixelFormat32bppARGB), all((INT)w * 2, (INT)h * 2, PixelFormat32bppARGB);
        to_bitmap(own, base);
        {   /* what is replaced goes before the scaling, with the pixel around it: its edge would be left over */
            gp::Graphics o(&own);
            o.SetCompositingMode(gp::CompositingModeSourceCopy);
            gp::SolidBrush none(gp::Color(0, 0, 0, 0));
            for (int c = 0; c < k_sheets[i].n; c++) {
                const Cell& a = k_sheets[i].cell[c];
                if (l.drawn[c]) o.FillRectangle(&none, a.x - 1, a.y - 1, a.w + 2, a.h + 2);
            }
        }
        gp::Graphics g(&all);
        smooth(g);
        gp::ImageAttributes edge;
        edge.SetWrapMode(gp::WrapModeTileFlipXY);   /* its edges as they are, not blended with nothing */
        g.DrawImage(&own, gp::RectF(0, 0, w * 2.f, h * 2.f), 0, 0, (float)w, (float)h, gp::UnitPixel, &edge);
        g.DrawImage(l.bmp.get(), 0, 0, (INT)w * 2, (INT)h * 2);
        g.Flush(gp::FlushIntentionSync);
        from_bitmap(all, &l.out);
        if (l.out.empty()) return 0;
    }
    out->w = w * 2;
    out->h = h * 2;
    out->rgba = l.out.data();
    out->key = (id ^ (u64)set * 0x9E3779B97F4A7C15ull) | 1u;
    return 1;
}

u32 state_hook(u64 id) { return sheet_of(id) < 0 ? 0u : 1u + (u32)st().now.load(); }

int size_hook(u32 w, u32 h)
{
    for (const Sheet& s : k_sheets) if (s.w == w && s.h == h) return 1;
    return 0;
}

/* ---- the two that are letters ---- */

/* "R1" and "L1" on the power up screens are text: a colour's mark, the letters, the mark that ends the colour, twenty-seven
 * bytes with the zero, one after the other in the language's pack, which stays where it is loaded. */
const int TEXT_BYTES = 27;
const char k_mark[] = "\xEF\x80\x86\xEE\xAF\x9C\xEE\xA5\x8E\xEE\x83\x9D", k_end[] = "\xEF\x80\x86\xEE\xBF\xBF\xEE\xBF\xBF\xEE\x83\xBF";
const char k_half[] = "\xEF\x80\x84\xEE\x8F\xB0\xEE\x80\x80";   /* half the size, from here on */

std::string text_of(int set, Btn b)
{
    std::string s = set == OWN ? b == L1 ? "L1" : "R1" : utf8(label_of(set, b).text);
    for (char c : s) if (!isalnum((unsigned char)c)) s.clear();   /* the games' letters have no others for sure */
    for (char& c : s) c = (char)toupper((unsigned char)c);
    if (s.empty()) s = b == L1 ? "L1" : "R1";
    s = s.size() <= 2 ? k_mark + s + k_end : k_mark + std::string(k_half) + s.substr(0, 5);
    s.resize(TEXT_BYTES, 0);
    return s;
}

/* The pair in the game's memory: looked for where memory is in use, a few hundred MB in some tens of ms. */
u8* find_texts(void)
{
    const std::string want = text_of(OWN, R1) + text_of(OWN, L1);
    const u8 *p = vm_base, *const end = vm_base + 0x50000000ull;
    MEMORY_BASIC_INFORMATION m;
    while (p < end && VirtualQuery(p, &m, sizeof m)) {
        const u8* const next = (const u8*)m.BaseAddress + m.RegionSize;
        if (m.State == MEM_COMMIT && (m.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(m.Protect & PAGE_GUARD))
            for (const u8 *a = p, *e = min(next, end); a + want.size() <= e; a++) {
                a = (const u8*)memchr(a, 0xEF, (size_t)(e - a) - want.size() + 1);
                if (!a) break;
                if (!memcmp(a, want.data(), want.size())) return (u8*)a;
            }
        p = next;
    }
    return NULL;
}

void put_texts(int set)
{
    static u8* at;
    static std::string put;
    static ULONGLONG next;
    if (at && memcmp(at, put.data(), put.size())) at = NULL;   /* another language's pack is there */
    if (!at) {
        if (GetTickCount64() < next) return;
        next = GetTickCount64() + 3000;
        if (!(at = find_texts())) return;
        put = text_of(OWN, R1) + text_of(OWN, L1);
        printf("[icons] the shoulder buttons' texts are at 0x%08X\n", (unsigned)(at - vm_base));
    }
    const std::string want = text_of(set, R1) + text_of(set, L1);
    if (want == put) return;
    memcpy(at, want.data(), want.size());
    put = want;
}

/* ---- the device in use ---- */

int wanted(void)
{
    const char* v = ps3_settings_str("input", "button_icons", "ORIGINS_BUTTON_ICONS", "auto");
    if (ps3_settings_ieq(v, "playstation")) return OWN;
    if (ps3_settings_ieq(v, "xbox")) return XBOX;
    if (ps3_settings_ieq(v, "nintendo")) return NINTENDO;
    if (ps3_settings_ieq(v, "keyboard")) return KEYBOARD;
    if (ps3_settings_ieq(v, "cycle")) return (int)(GetTickCount64() / 4000 % SETS);
    const int kind = ps3_pad_kind();
    return kind == PS3_PAD_KIND_XBOX ? XBOX : kind == PS3_PAD_KIND_NINTENDO ? NINTENDO : kind == PS3_PAD_KIND_KEYBOARD ? KEYBOARD : OWN;
}

void watch(void)
{
    static const char* const name[] = { "PlayStation (the games' own)", "Xbox", "Nintendo", "keyboard" };
    const ULONGLONG t0 = GetTickCount64();
    if (!draw_all()) {
        printf("[icons] GDI+ did not start: the games' own buttons\n");
        return;
    }
    printf("[icons] button pictures drawn in %llu ms\n", GetTickCount64() - t0);
    for (int said = 0;; Sleep(50)) {
        const int set = wanted();
        put_texts(set);
        if (st().now.exchange(set) == set) continue;
        if (said++ < 40) printf("[icons] %s\n", name[set]);
        const std::string x = utf8(label_of(set, CROSS).text), o = utf8(label_of(set, CIRCLE).text);
        rsx_d3d12_backend_dialog_buttons(set == OWN ? NULL : x.c_str(), set == OWN ? NULL : o.c_str());
        rsx_tex_pictures_ready();
    }
}

}  // namespace

extern "C" const rsx_tex_hooks* origins_icons_start(void)
{
    static const rsx_tex_hooks k = { has_hook, picture_hook, nullptr, nullptr, state_hook, size_hook };
    std::thread(watch).detach();
    return &k;
}

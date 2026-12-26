/* The launcher's pictures (launcher_art.h). Each world is drawn once for the window's scale and kept as a bitmap; only
 * the chain and the two shapes the bitmaps fill are drawn again while the choice moves over. */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "launcher_art.h"

typedef D2D1_MATRIX_3X2_F M;
static ID2D1Factory* s_f;
static ID2D1RenderTarget* s_t;            /* drawn to now: a world's own, or the window's */
static ID2D1RenderTarget* s_window;
static ID2D1SolidColorBrush* s_b;
static ID2D1Bitmap* s_world[2];
static ID2D1BitmapBrush* s_fill[2];

static const float SQ = 720;              /* a world is a square of this */
static const float SEAM_TOP = 706, SEAM_LEAN = 88, SEAM_MOVE = 204;

template <class T> static void drop(T*& p) { if (p) p->Release(); p = NULL; }

static ID2D1SolidColorBrush* ink(unsigned rgb, float a = 1)
{
    s_b->SetColor(D2D1::ColorF(rgb, a));
    return s_b;
}

/* An SVG path's data: M L H V C Q Z, and l q after a point. */
static ID2D1PathGeometry* shape(const char* d)
{
    ID2D1PathGeometry* g = NULL;
    ID2D1GeometrySink* k = NULL;
    if (FAILED(s_f->CreatePathGeometry(&g)) || FAILED(g->Open(&k))) { drop(g); return NULL; }
    k->SetFillMode(D2D1_FILL_MODE_WINDING);
    D2D1_POINT_2F p = {}, start = {};
    bool open = false;
    char c = 0;
    while (*d) {
        if (*d == ' ' || *d == ',') { d++; continue; }
        if ((*d >= 'A' && *d <= 'Z') || (*d >= 'a' && *d <= 'z')) c = *d++;
        if (c == 'Z') {
            if (open) k->EndFigure(D2D1_FIGURE_END_CLOSED);
            open = false;
            p = start;
            continue;
        }
        float v[6];
        const int n = c == 'C' ? 6 : c == 'Q' || c == 'q' ? 4 : c == 'H' || c == 'V' ? 1 : 2;
        for (int i = 0; i < n; i++) {
            char* e;
            while (*d == ' ' || *d == ',') d++;
            v[i] = strtof(d, &e);
            if (e == d) { d += *d != 0; v[i] = 0; } else d = e;
        }
        if (c == 'l' || c == 'q') for (int i = 0; i < n; i += 2) { v[i] += p.x; v[i + 1] += p.y; }
        if (c == 'M') {
            if (open) k->EndFigure(D2D1_FIGURE_END_OPEN);
            start = { v[0], v[1] };
            k->BeginFigure(start, D2D1_FIGURE_BEGIN_FILLED);
            open = true;
            c = 'L';
            p = start;
            continue;
        }
        D2D1_POINT_2F to = c == 'H' ? D2D1::Point2F(v[0], p.y) : c == 'V' ? D2D1::Point2F(p.x, v[0]) : D2D1::Point2F(v[n - 2], v[n - 1]);
        if (c == 'C') k->AddBezier(D2D1::BezierSegment({ v[0], v[1] }, { v[2], v[3] }, to));
        else if (c == 'Q' || c == 'q') k->AddQuadraticBezier(D2D1::QuadraticBezierSegment({ v[0], v[1] }, to));
        else k->AddLine(to);
        p = to;
    }
    if (open) k->EndFigure(D2D1_FIGURE_END_OPEN);
    k->Close();
    drop(k);
    return g;
}

static void fill(const char* d, unsigned rgb, float a = 1)
{
    ID2D1PathGeometry* g = shape(d);
    if (g) s_t->FillGeometry(g, ink(rgb, a));
    drop(g);
}

static void line(const char* d, unsigned rgb, float w, float a = 1)
{
    ID2D1PathGeometry* g = shape(d);
    if (g) s_t->DrawGeometry(g, ink(rgb, a), w);
    drop(g);
}

static void rect(float x, float y, float w, float h, unsigned rgb, float a = 1) { s_t->FillRectangle(D2D1::RectF(x, y, x + w, y + h), ink(rgb, a)); }

struct Stop { float at; unsigned rgb; float a; };
static void shade(D2D1_RECT_F r, const Stop* s, int n)   /* from its top to its bottom */
{
    D2D1_GRADIENT_STOP st[4];
    for (int i = 0; i < n; i++) st[i] = { s[i].at, D2D1::ColorF(s[i].rgb, s[i].a) };
    ID2D1GradientStopCollection* c = NULL;
    ID2D1LinearGradientBrush* g = NULL;
    if (SUCCEEDED(s_t->CreateGradientStopCollection(st, (UINT32)n, &c)) &&
        SUCCEEDED(s_t->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ 0, r.top }, { 0, r.bottom }), c, &g)))
        s_t->FillRectangle(r, g);
    drop(g);
    drop(c);
}

static void ship(float x, float y)
{
    const unsigned dark = 0x1C0A08;
    s_t->SetTransform(D2D1::Matrix3x2F::Translation(x, y));
    fill("M-8,34 L18,40 C60,60 200,60 244,34 C262,22 262,-6 246,-14 C254,2 246,16 226,20 L30,24 Z", dark);
    fill("M70,-84 H180 C190,-50 188,-20 176,2 C140,-8 110,-8 76,2 C66,-24 64,-54 70,-84Z", dark);
    line("M124,24 V-92", dark, 5);
    for (int i = 0; i < 13; i++) s_t->DrawLine({ 48 + 13.0f * (float)i, 44 }, { 34 + 13.0f * (float)i, 78 }, ink(dark), 3);
    s_t->SetTransform(D2D1::Matrix3x2F::Identity());
}

static void sun(void)
{
    static const Stop sky[] = { { 0, 0x2B0F12, 1 }, { .38f, 0x8F2F17, 1 }, { .68f, 0xF08A2C, 1 }, { .7f, 0xFFC56A, 1 } };
    static const Stop sea[] = { { 0, 0xA5431A, 1 }, { .35f, 0x4A170F, 1 }, { 1, 0x140707, 1 } };
    static const Stop low[] = { { 0, 0x120606, 0 }, { 1, 0x120606, .9f } };
    shade(D2D1::RectF(0, 0, SQ, SQ), sky, 4);
    const D2D1_POINT_2F c = { 450, 330 };
    for (int i = 0; i < 40; i++) {
        s_t->SetTransform(D2D1::Matrix3x2F::Rotation(9.0f * (float)i) * D2D1::Matrix3x2F::Translation(c.x, c.y));
        fill(i % 2 ? "M-7,-168 L0,-300 L7,-168Z" : "M-7,-168 L0,-420 L7,-168Z", 0xFFD68A, i % 2 ? .12f : .22f);
    }
    s_t->SetTransform(D2D1::Matrix3x2F::Identity());
    s_t->DrawEllipse(D2D1::Ellipse(c, 158, 158), ink(0xFFD68A, .7f), 3);
    s_t->FillEllipse(D2D1::Ellipse(c, 146, 146), ink(0xFFE2A6));
    shade(D2D1::RectF(0, 455, SQ, SQ), sea, 3);
    for (int i = 0; i < 16; i++) {
        const float w = 130 - 6 * (float)i;
        rect(c.x - w + (float)(i * 37 % 30), 462 + 9 * (float)i, w * 1.7f, 2 + .25f * (float)i, 0xFFD68A, .75f - .043f * (float)i);
    }
    ship(362, 440);
    fill("M0,560 C140,520 260,600 420,585 C530,575 640,560 720,590 V720 H0Z", 0x120606);
    shade(D2D1::RectF(0, 288, SQ, 590), low, 2);
    rect(0, 590, SQ, 130, 0x120606, .9f);
}

static void wave(float y, unsigned rgb, float a, float k)
{
    char d[1200];
    int n = snprintf(d, sizeof d, "M-40,%g", y);
    for (int i = 0; i < 6; i++)
        n += snprintf(d + n, sizeof d - (size_t)n, " q%g,%g %g,%g q%g,%g %g,%g q%g,%g %g,%g", k * .25f, -a, k * .55f, -a * .9f, k * .18f, a * .12f,
                      k * .12f, a * .42f, k * .1f, a * .5f, k * .33f, a * .48f);
    snprintf(d + n, sizeof d - (size_t)n, " V760 H-40Z");
    fill(d, rgb);
}

static void storm(void)
{
    static const Stop sky[] = { { 0, 0x06161D, 1 }, { .5f, 0x1D545C, 1 }, { .75f, 0x5A9A96, 1 } };
    static const Stop low[] = { { 0, 0x06161D, 0 }, { 1, 0x04141A, .87f } };
    const unsigned dark = 0x082229;
    shade(D2D1::RectF(0, 0, SQ, SQ), sky, 3);
    line("M452,0 L418,120 L446,128 L396,262 L420,268 L380,372", 0xE9FBF6, 3.5f);
    line("M418,120 L360,176 L366,214", 0xE9FBF6, 2, .6f);
    s_t->SetTransform(D2D1::Matrix3x2F::Rotation(7) * D2D1::Matrix3x2F::Translation(330, 150));
    fill("M-9,40 H9 V480 H-9Z", dark);
    fill("M0,-70 L16,-28 L7,-30 V46 H-7 V-30 L-16,-28Z", dark);
    fill("M-74,-34 L-56,4 L-65,2 C-62,40 -40,52 0,52 C40,52 62,40 65,2 L56,4 L74,-34 C88,40 60,74 0,74 C-60,74 -88,40 -74,-34Z", dark);
    rect(-18, 74, 36, 12, dark);
    s_t->SetTransform(D2D1::Matrix3x2F::Rotation(-9) * D2D1::Matrix3x2F::Translation(150, 410));
    rect(0, 0, 60, 200, dark);
    rect(-10, -14, 80, 14, dark);
    s_t->SetTransform(D2D1::Matrix3x2F::Rotation(14) * D2D1::Matrix3x2F::Translation(500, 430));
    rect(0, 0, 52, 200, dark);
    s_t->SetTransform(D2D1::Matrix3x2F::Identity());
    for (int i = 0; i < 90; i++) {
        const float x = (float)(i * 83 % 760), y = (float)(i * 137 % 640);
        s_t->DrawLine({ x, y }, { x - 16, y + 52 }, ink(0xDFF5F0, .17f), 1);
    }
    wave(520, 0x2F757A, 46, 150);
    wave(565, 0x174C55, 58, 190);
    wave(628, 0x07232B, 52, 230);
    shade(D2D1::RectF(0, 324, SQ, 634), low, 2);
    rect(0, 634, SQ, 86, 0x04141A, .87f);
}

void art_release(void)
{
    for (int i = 0; i < 2; i++) {
        drop(s_fill[i]);
        drop(s_world[i]);
    }
    drop(s_b);
}

bool art_make(ID2D1Factory* d2d, ID2D1RenderTarget* rt)
{
    s_f = d2d;
    s_t = s_window = rt;
    art_release();
    bool ok = SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0), &s_b));
    for (int i = 0; i < 2 && ok; i++) {
        ID2D1BitmapRenderTarget* t = NULL;
        ok = SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1::SizeF(SQ, SQ), &t));
        if (!ok) break;
        s_t = t;   /* a compatible target shares its maker's brushes */
        t->BeginDraw();
        if (i) storm(); else sun();
        ok = SUCCEEDED(t->EndDraw()) && SUCCEEDED(t->GetBitmap(&s_world[i])) && SUCCEEDED(rt->CreateBitmapBrush(s_world[i], &s_fill[i]));
        s_t = rt;
        drop(t);
    }
    return ok;
}

bool art_ready(void) { return s_fill[1] != NULL; }

float art_seam(float at, float y) { return SEAM_TOP - SEAM_MOVE * at - SEAM_LEAN * y / ART_H; }

void art_worlds(float at)
{
    const float x[2] = { -150 * at, 510 - 110 * at };   /* they move less than the chain does */
    s_window->DrawBitmap(s_world[1], D2D1::RectF(x[1], 0, x[1] + SQ, SQ));
    char d[128];
    snprintf(d, sizeof d, "M0,0 L%g,0 L%g,720 L0,720Z", art_seam(at, 0), art_seam(at, ART_H));
    ID2D1PathGeometry* g = shape(d);
    s_fill[0]->SetTransform(D2D1::Matrix3x2F::Translation(x[0], 0));
    if (g) s_window->FillGeometry(g, s_fill[0]);
    drop(g);
    for (int i = 0; i < 34; i++) {
        const float y = -6 + 732 * (float)i / 33, cx = art_seam(at, y);
        s_window->SetTransform(D2D1::Matrix3x2F::Rotation(7) * D2D1::Matrix3x2F::Translation(cx, y));
        if (i % 2) s_window->DrawEllipse(D2D1::Ellipse({ 0, 0 }, 8, 15), ink(0xCBB68E), 5);
        else s_window->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(-3, -16, 3, 16), 3, 3), ink(0x8B7750));
    }
    s_window->SetTransform(D2D1::Matrix3x2F::Identity());
}

void art_strip(int which, D2D1_RECT_F r)
{
    static const float from[2] = { 400, 278 };   /* the ship under the sun; the trident */
    const float w = r.right - r.left;
    s_window->DrawBitmap(s_world[which], r, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                         D2D1::RectF(from[which], r.top, from[which] + w, r.bottom));
}

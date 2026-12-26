/*
 * Origins-R -- the frame rate on the screen (display.show_fps = overlay)
 *
 * A small plate in the top right corner that looks like the launcher: its dark ground, a serif for the number, and
 * at the left edge a bar in the colour of the game's world there, ember for Chains of Olympus and the sea's
 * teal for Ghost of Sparta. Under the number runs a line of the last frames, flat while they come evenly and with a peak
 * where one was late. The renderer's thread for its panels calls this ten times a second (ps3recomp's
 * rsx_d3d12_backend_overlay_painter) and shows the picture.
 */
#include "rsx_d3d12_backend.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

extern "C" int origins_program_index(const char* name);

enum : uint32_t { C_BG = 0x101317, C_EDGE = 0x3A424B, C_TEXT = 0xF3E9D8, C_MUTED = 0xA7A398, C_EMBER = 0xFF9A3C, C_TEAL = 0x63CFC6,
                  C_AMBER = 0xFFC56A, C_RED = 0xFF8168 };
static const int FINE = 4, FRAMES = 40;   /* the text is drawn this many times larger; the frames the line shows */
static uint32_t s_accent = C_EMBER;

/* rgb over a premultiplied pixel, its red in the lowest byte. */
static void over(u32& p, uint32_t rgb, float a)
{
    const float c[4] = { (float)(rgb >> 16 & 255), (float)(rgb >> 8 & 255), (float)(rgb & 255), 255.0f };
    u32 o = 0;
    for (int i = 0; i < 4; i++)
        o |= (u32)std::min(255.0f, c[i] * a + (float)(p >> (8 * i) & 255) * (1.0f - a) + 0.5f) << (8 * i);
    p = o;
}

/* How much of the pixel at x, y is inside a w x h box with round corners. */
static float inside(float x, float y, float w, float h, float r)
{
    const float dx = fabsf(x - w / 2) - (w / 2 - r), dy = fabsf(y - h / 2) - (h / 2 - r);
    const float d = std::min(std::max(dx, dy), 0.0f) + hypotf(std::max(dx, 0.0f), std::max(dy, 0.0f)) - r;
    return std::clamp(0.5f - d, 0.0f, 1.0f);
}

static int CALLBACK found(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p)
{
    *(bool*)p = true;
    return 0;
}

/* The text's canvas and its two fonts, for one scale. */
struct Pen {
    HDC dc = NULL;
    HFONT number = NULL, label = NULL;
    uint32_t* bits = NULL;
    int w = 0, h = 0;

    bool make(float u, int width, int height)
    {
        if (!dc && !(dc = CreateCompatibleDC(NULL))) return false;
        w = width * FINE;
        h = height * FINE;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;   /* top-down */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, NULL, 0);
        if (!bmp) return false;
        HGDIOBJ old = SelectObject(dc, bmp);
        if (GetObjectType(old) == OBJ_BITMAP) DeleteObject(old);
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        /* The digits of the launcher's Sitka hang below the line, a 4 into the frames'; these all stand on it. */
        wcscpy_s(lf.lfFaceName, L"Palatino Linotype");
        bool there = false;
        EnumFontFamiliesExW(dc, &lf, found, (LPARAM)&there, 0);
        const auto font = [&](float size, int weight, const wchar_t* face) {
            return CreateFontW(-(int)lroundf(size * u * FINE), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
        };
        HFONT was[2] = { number, label };
        number = font(20.0f, FW_BOLD, there ? L"Palatino Linotype" : L"Times New Roman");
        label = font(9.5f, FW_BOLD, L"Segoe UI");
        SelectObject(dc, number);
        for (HFONT f : was)
            if (f) DeleteObject(f);
        SetBkMode(dc, TRANSPARENT);
        SetTextAlign(dc, TA_LEFT | TA_BASELINE);
        SetTextColor(dc, RGB(255, 255, 255));
        return number && label;
    }
    int width(HFONT f, const char* s, int apart)
    {
        SIZE z = {};
        SelectObject(dc, f);
        SetTextCharacterExtra(dc, apart);
        GetTextExtentPoint32A(dc, s, (int)strlen(s), &z);
        return z.cx;
    }
    /* In pixels of the canvas; the text's coverage goes over img in rgb. */
    void write(u32* img, int pitch, HFONT f, const char* s, int apart, int x, int y, uint32_t rgb)
    {
        memset(bits, 0, (size_t)w * h * 4);
        SelectObject(dc, f);
        SetTextCharacterExtra(dc, apart);
        TextOutA(dc, x, y, s, (int)strlen(s));
        GdiFlush();
        for (int py = 0; py < h / FINE; py++)
            for (int px = 0; px < w / FINE; px++) {
                int sum = 0;
                for (int k = 0; k < FINE * FINE; k++) sum += bits[(size_t)(py * FINE + k / FINE) * w + px * FINE + k % FINE] & 255;
                if (sum) over(img[(size_t)py * pitch + px], rgb, (float)sum / (255.0f * FINE * FINE));
            }
    }
};

static int paint(u32* img, int pitch, int max_w, int max_h, int lines, const rsx_overlay_frames* f, int* pw, int* ph, int* margin)
{
    static Pen pen;
    static int made;
    const float u = std::clamp((float)lines / 720.0f, 0.75f, 4.0f);
    const auto U = [u](float v) { return (int)lroundf(v * u); };
    const int most = std::min(U(110), max_w), H = std::min(U(33), max_h);
    if (made != lines) {
        made = 0;
        if (!pen.make(u, most, H)) return 0;
        made = lines;
    }

    char n[8] = "--";
    if (f->fps > 0) snprintf(n, sizeof n, "%d", (int)std::min(f->fps + 0.5, 999.0));
    /* As wide as the digits need, not as these are: it would jump about. */
    std::string wide(std::max<size_t>(strlen(n), 2), '0');
    const int apart = U(0.8f * FINE), x0 = U(11) * FINE;
    const int nw = std::max(pen.width(pen.number, wide.c_str(), 0), pen.width(pen.number, n, 0)), lw = pen.width(pen.label, "FPS", apart);
    const int W = std::min((x0 + nw + lw) / FINE + U(4) + U(8), most);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            u32& p = img[(size_t)y * pitch + x];
            const float fx = (float)x + 0.5f, fy = (float)y + 0.5f, r = 4 * u, b = std::max(1.0f, u * 0.8f);
            const float in = inside(fx, fy, (float)W, (float)H, r);
            const float core = inside(fx - b, fy - b, (float)W - 2 * b, (float)H - 2 * b, r - b);
            p = 0;
            over(p, C_BG, in * 0.80f);
            over(p, C_EDGE, (in - core) * 0.55f);
            over(p, s_accent, in * std::clamp(3 * u - (float)x, 0.0f, 1.0f));
        }

    /* 60 is the games' rate and 30 the movies': either is as it should be. */
    const double v = f->fps;
    const uint32_t rgb = v <= 0 ? C_MUTED : v >= 55 || (v >= 28 && v <= 32) ? C_TEXT : v >= 28 ? C_AMBER : C_RED;
    const int base = U(19) * FINE;
    pen.write(img, pitch, pen.number, n, 0, x0 + nw - pen.width(pen.number, n, 0), base, rgb);
    pen.write(img, pitch, pen.label, "FPS", apart, x0 + nw + U(4) * FINE, base, C_MUTED);

    /* The last frames against the middle one of them: nothing up to a quarter later, the full height at three times. */
    const int count = std::min<int>(FRAMES, f->frames);
    std::vector<float> t(f->frame_ms + f->frames - count, f->frame_ms + f->frames), s = t;
    std::sort(s.begin(), s.end());
    const float mid = count ? s[(size_t)count / 2] : 0;
    const float left = (float)U(11), right = (float)(W - U(8)), foot = (float)(H - U(5)), thick = std::max(1.0f, 1.1f * u);
    const auto high = [&](int i) { return mid > 0 ? std::clamp((t[(size_t)i] / mid - 1.25f) / 1.75f, 0.0f, 1.0f) * 5 * u : 0.0f; };
    for (int x = (int)left; count > 1 && x < (int)right; x++) {
        /* what the line spans within this column: a frame lies between two, and its peak must not fall through */
        const float a = ((float)x - left) / (right - left) * (float)(count - 1), b = a + (float)(count - 1) / (right - left);
        float lo = 1e9f, hi = -1e9f;
        const auto at = [&](float q) {
            const int i = std::min((int)q, count - 2);
            const float h = high(i) + (high(i + 1) - high(i)) * std::min(q - (float)i, 1.0f);
            lo = std::min(lo, h);
            hi = std::max(hi, h);
        };
        at(a);
        at(b);
        for (int i = (int)ceilf(a); (float)i < b && i < count; i++) at((float)i);
        const float y1 = foot + thick / 2 - lo, y0 = foot - thick / 2 - hi;
        for (int y = std::max(0, (int)y0); y < H && (float)y < y1; y++) {
            const float cover = std::min((float)y + 1, y1) - std::max((float)y, y0);
            if (cover > 0) over(img[(size_t)y * pitch + x], s_accent, cover * 0.9f);
        }
    }
    *pw = W;
    *ph = H;
    *margin = U(12);
    return 1;
}

extern "C" void origins_fps_counter_start(int program)
{
    if (program == origins_program_index("gos")) s_accent = C_TEAL;
    rsx_d3d12_backend_overlay_painter(paint);
}

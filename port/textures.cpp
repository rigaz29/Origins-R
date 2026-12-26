/*
 * Mods: pictures of the player's in place of the games' textures (textures.h, docs/MODS.md). After Ascension-R's
 * port/textures.cpp.
 *
 * mods/<name>/ has PNG or DDS files, each named by the id of the texture it stands for, sixteen hex digits, with anything
 * after an underscore; in its folders coo and gos those for one game. The ids are the backend's (rsx_tex_replace.h) and
 * can be worked out from the disc, which scripts/textures.py does. Where two mods have the same texture, the one with fewer
 * pictures wins: a mod for one thing goes over a pack for everything.
 *
 * A picture is read on a thread of its own when its texture is first drawn; the game's own is drawn until then. mods.use
 * switches all of them while the game runs, mods.off names the ones left out ('|' between them).
 */
#include <windows.h>
#include <algorithm>
using std::max;
using std::min;
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include "session.h"
#include "textures.h"
#include "libs/codec/stb_image.h"
#include "ps3emu/ps3_settings.h"
#include "rsx_tex_replace.h"

extern "C" const rsx_tex_hooks* origins_icons_start(void);   /* button_icons.cpp: its own pictures */

namespace {

typedef std::vector<u8> Bytes;

/* Its texels, or with form a DDS's blocks and their levels. */
struct Picture { u32 w, h, form, levels; Bytes data; u64 used; };
struct File { std::wstring path; u64 bytes; };
typedef std::unordered_map<u64, File> Files;

struct State {
    std::mutex mu;
    std::condition_variable wake;
    Files files;                                           /* set before the backend starts, the same from then on */
    std::unordered_map<u64, std::shared_ptr<Picture>> have;
    std::unordered_set<u64> asked, bad;
    std::deque<u64> queue;
    std::shared_ptr<Picture> held;                         /* the backend's until the next call */
    size_t bytes = 0;
    u64 tick = 0;
    std::atomic<bool> on{ false };
    const rsx_tex_hooks* icons = NULL;
};
State& st()
{
    static State* s = new State;   /* never freed: the backend may call in as the process ends */
    return *s;
}
const size_t KEPT = 256u << 20;     /* pictures already uploaded, for when the backend let one go */

std::string utf8(const std::wstring& w)
{
    std::string s((size_t)WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], (int)s.size(), NULL, NULL);
    return s;
}

/* ---- the files ---- */

bool ends(const std::wstring& s, const wchar_t* with)
{
    const size_t n = wcslen(with);
    return s.size() >= n && !_wcsicmp(s.c_str() + s.size() - n, with);
}

bool id_of(const std::wstring& name, u64* id)
{
    if (name.size() < 20 || (name[16] != L'.' && name[16] != L'_') || (!ends(name, L".png") && !ends(name, L".dds"))) return false;
    u64 v = 0;
    for (int i = 0; i < 16; i++) {
        const wchar_t c = name[i];
        if (!iswxdigit(c) || c > L'f') return false;
        v = v << 4 | (u64)(c <= L'9' ? c - L'0' : (c | 32) - L'a' + 10);
    }
    *id = v;
    return true;
}

/* program -1: whatever it is for. */
void index(const std::wstring& dir, int program, int depth, Files* out)
{
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = f.cFileName;
        u64 id;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            const int of = !_wcsicmp(name.c_str(), L"coo") ? 1 : !_wcsicmp(name.c_str(), L"gos") ? 2 : 0;
            if (name[0] != L'.' && depth < 8 && (program < 0 || !of || of == program)) index(dir + L"\\" + name, program, depth + 1, out);
        } else if (id_of(name, &id)) {
            File& at = (*out)[id];
            if (at.path.empty() || ends(name, L".dds")) at = { dir + L"\\" + name, (u64)f.nFileSizeHigh << 32 | f.nFileSizeLow };
        }
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

bool read_file(const std::wstring& path, Bytes* out, size_t most = 0x40000000)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER n;
    DWORD got = 0;
    bool ok = GetFileSizeEx(h, &n) && n.QuadPart > 0;
    if (ok) {
        out->resize((size_t)min(n.QuadPart, (LONGLONG)most));
        ok = ReadFile(h, out->data(), (DWORD)out->size(), &got, NULL) && got == out->size();
    }
    CloseHandle(h);
    return ok;
}

/* ---- DDS ---- */

struct Dds { u32 w, h, form, levels, at; };

/* Why it is not taken, or NULL. Blocks only: a picture of plain texels can be a PNG. */
const char* dds_head(const u8* b, size_t n, Dds* d)
{
    u32 v[37] = {};
    if (n < 128 || memcmp(b, "DDS ", 4)) return "not a DDS";
    memcpy(v, b, min(n, sizeof v));
    const u32 cc = v[21];
    d->h = v[3];
    d->w = v[4];
    d->at = 128;
    d->form = RSX_TEXPIC_RGBA8;
    if (v[28] & 0x200200u) return "a cube or a volume";
    if (v[20] & 4u) {
        if (cc == '1TXD') d->form = RSX_TEXPIC_BC1;
        else if (cc == '3TXD') d->form = RSX_TEXPIC_BC2;
        else if (cc == '5TXD') d->form = RSX_TEXPIC_BC3;
        else if (cc == '01XD' && n >= 148 && v[33] == 3 && v[35] <= 1) {
            d->at = 148;
            d->form = v[32] >= 70 && v[32] <= 72 ? RSX_TEXPIC_BC1 : v[32] >= 73 && v[32] <= 75 ? RSX_TEXPIC_BC2
                    : v[32] >= 76 && v[32] <= 78 ? RSX_TEXPIC_BC3 : v[32] >= 97 && v[32] <= 99 ? RSX_TEXPIC_BC7 : RSX_TEXPIC_RGBA8;
        }
    }
    if (d->form == RSX_TEXPIC_RGBA8) return "not BC1, BC2, BC3 or BC7";
    if (!d->w || !d->h || d->w > 16384 || d->h > 16384 || ((d->w | d->h) & 3u)) return "its sides are not multiples of 4";
    u32 most = 1;
    while (max(d->w, d->h) >> most) most++;
    d->levels = (v[2] & 0x20000u) && v[7] ? min(v[7], most) : 1;
    return NULL;
}

const char* load(const std::wstring& path, Picture* p)
{
    Bytes b;
    if (!read_file(path, &b)) return "cannot be read";
    if (ends(path, L".dds")) {
        Dds d;
        if (const char* why = dds_head(b.data(), b.size(), &d)) return why;
        const u64 want = rsx_tex_bc_chain_bytes(d.form, d.w, d.h, d.levels);
        if (b.size() < d.at + want) return "shorter than its levels";
        p->w = d.w;
        p->h = d.h;
        p->form = d.form;
        p->levels = d.levels;
        p->data.assign(b.begin() + d.at, b.begin() + d.at + (ptrdiff_t)want);
        return NULL;
    }
    int w, h, n;
    u8* t = stbi_load_from_memory(b.data(), (int)b.size(), &w, &h, &n, 4);
    if (!t) return "not a PNG this program can read";
    p->w = (u32)w;
    p->h = (u32)h;
    p->form = RSX_TEXPIC_RGBA8;
    p->levels = 0;
    p->data.assign(t, t + (size_t)w * h * 4);
    stbi_image_free(t);
    return NULL;
}

void loader(void)
{
    State& s = st();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    std::unique_lock<std::mutex> lk(s.mu);
    for (;;) {
        s.wake.wait(lk, [&] { return !s.queue.empty(); });
        const u64 id = s.queue.front();
        s.queue.pop_front();
        const std::wstring path = s.files.find(id)->second.path;
        lk.unlock();
        std::shared_ptr<Picture> p = std::make_shared<Picture>();
        const char* why = load(path, p.get());
        /* Not all at once: a level's few hundred uploaded in one frame held it for a tenth of a second. Both threads
         * together bring half a GB a second. */
        if (!why) Sleep((DWORD)(p->data.size() >> 18));
        if (why) printf("[mods] %s: %s, so the game's own texture stays\n", utf8(path).c_str(), why);
        lk.lock();
        s.asked.erase(id);
        if (why) {
            s.bad.insert(id);
        } else {
            while (!s.have.empty() && s.bytes + p->data.size() > KEPT) {
                auto old = s.have.begin();
                for (auto i = s.have.begin(); i != s.have.end(); ++i) if (i->second->used < old->second->used) old = i;
                s.bytes -= old->second->data.size();
                s.have.erase(old);
            }
            p->used = ++s.tick;
            s.bytes += p->data.size();
            s.have[id] = p;
        }
        rsx_tex_pictures_ready();
    }
}

/* ---- the backend's hooks: a button's picture first, where the ones in use are not the games' own ---- */

int has_hook(u64 id)
{
    State& s = st();
    if (const int k = s.icons->has(id)) return k;
    return s.on && s.files.count(id) ? 1 : 0;
}

int picture_hook(u64 id, u32 w, u32 h, const u8* base, rsx_tex_picture* out)
{
    State& s = st();
    if (base) return s.icons->picture(id, w, h, base, out);
    std::lock_guard<std::mutex> lk(s.mu);
    if (s.bad.count(id)) return 0;
    auto i = s.have.find(id);
    if (i == s.have.end()) {
        if (s.asked.insert(id).second) {
            s.queue.push_back(id);
            s.wake.notify_one();
        }
        return RSX_TEXPIC_LATER;
    }
    s.held = i->second;
    const Picture& p = *s.held;
    s.held->used = ++s.tick;
    out->w = p.w;
    out->h = p.h;
    out->key = id * 0x9E3779B97F4A7C15ull | 1u;
    out->form = p.form;
    if (p.form == RSX_TEXPIC_RGBA8) {
        out->rgba = p.data.data();
    } else {
        out->levels = p.levels;
        out->data = p.data.data();
        out->data_bytes = p.data.size();
    }
    return 1;
}

int ready_hook(u64 id)
{
    State& s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return !s.asked.count(id);
}

u32 state_hook(u64 id)
{
    State& s = st();
    const u32 k = s.icons->state(id), m = s.files.count(id) ? 1u + (u32)s.on.load() : 0u;
    return k | m << 8;
}

int size_hook(u32 w, u32 h) { return !st().files.empty() || st().icons->size(w, h); }

/* What the pictures take on the GPU: a DDS as much as its file, a PNG by the size it says it has. */
u64 gpu_bytes(void)
{
    u64 n = 0;
    Bytes b;
    for (const auto& f : st().files)
        if (ends(f.second.path, L".dds")) n += f.second.bytes;
        else if (read_file(f.second.path, &b, 24) && b.size() == 24) n += (u64)(b[18] << 8 | b[19]) * (u64)(b[22] << 8 | b[23]) * 16 / 3;
    return n;
}

bool wanted(void) { return ps3_settings_bool("mods", "use", "ORIGINS_MODS", 1) != 0; }

void watch(void)
{
    State& s = st();
    for (;; Sleep(50)) {
        const bool on = wanted();
        if (s.on.exchange(on) != on) rsx_tex_pictures_ready();
    }
}

std::string off_list(void) { return "|" + std::string(ps3_settings_str("mods", "off", NULL, "")) + "|"; }

std::vector<std::wstring> folders(void)
{
    std::vector<std::wstring> v;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((origins_mods_folder() + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && f.cFileName[0] != L'.') v.push_back(f.cFileName);
    } while (FindNextFileW(h, &f));
    FindClose(h);
    std::sort(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    return v;
}

}  // namespace

std::wstring origins_mods_folder(void)
{
    const wchar_t* e = _wgetenv(L"ORIGINS_MODS_DIR");
    return e && *e ? e : std::wstring(session_home()) + L"\\mods";
}

std::vector<Mod> origins_mods(void)
{
    std::vector<Mod> v;
    const std::string off = off_list();
    for (const std::wstring& n : folders()) {
        Files f;
        unsigned long long bytes = 0;
        index(origins_mods_folder() + L"\\" + n, -1, 0, &f);
        for (const auto& i : f) bytes += i.second.bytes;
        v.push_back({ n, off.find("|" + utf8(n) + "|") == std::string::npos, (int)f.size(), bytes });
    }
    return v;
}

void origins_mod_switch(const std::wstring& name, bool on)
{
    const std::string n = utf8(name) + "|";
    std::string off = off_list();
    const size_t at = off.find("|" + n);
    if (on == (at == std::string::npos)) return;
    if (on) off.erase(at + 1, n.size());
    else off += n;
    while (!off.empty() && off[0] == '|') off.erase(0, 1);
    while (!off.empty() && off.back() == '|') off.pop_back();
    ps3_settings_change("mods", "off", off.c_str());
}

extern "C" void origins_textures_start(int program)
{
    State& s = st();
    s.icons = origins_icons_start();
    struct One { std::wstring name; Files files; };
    std::vector<One> all;
    const std::string off = off_list();
    for (const std::wstring& n : folders()) {
        One o;
        o.name = n;
        if (off.find("|" + utf8(n) + "|") == std::string::npos) index(origins_mods_folder() + L"\\" + n, program, 0, &o.files);
        if (!o.files.empty()) all.push_back(std::move(o));
    }
    std::stable_sort(all.begin(), all.end(), [](const One& a, const One& b) { return a.files.size() < b.files.size(); });
    for (const One& o : all) {
        const size_t had = s.files.size();
        s.files.insert(o.files.begin(), o.files.end());
        printf("[mods] %s: pictures for %zu textures, %zu of them another mod's\n", utf8(o.name).c_str(), o.files.size(),
               o.files.size() - (s.files.size() - had));
    }
    if (!s.files.empty()) {
        const u64 n = gpu_bytes();
        rsx_tex_set_pictures_bytes(n);
        s.on = wanted();
        printf("[mods] %zu pictures, %llu MB on the GPU with all of them there; %s\n", s.files.size(), n >> 20, s.on ? "on" : "off");
        for (int i = 0; i < 2; i++) std::thread(loader).detach();
        std::thread(watch).detach();
    }
    static const rsx_tex_hooks k = { has_hook, picture_hook, nullptr, ready_hook, state_hook, size_hook };
    rsx_tex_set_hooks(&k);
}

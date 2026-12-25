/*
 * The games' shaders built before they are drawn with.
 *
 * Both games and the menu draw with a few dozen programs, all in USRDIR/data/common/shaders and a few in the ELFs, as
 * Cg writes them (CgBinaryProgram). Compiled at the first draw instead, each stops the picture for 40-350 ms. The first
 * start, and the first of a new build or graphics driver, runs this executable once more with --build-shaders and waits
 * for it: the vertex programs into the shader cache, the fragment programs beside it, and both through the driver.
 * <cache>.built says for what it was done. Whatever is missing after that is compiled at its first draw, as before.
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>
#include "ps3emu/ps3_settings.h"
#include "rsx_d3d12_backend.h"
#include "shader_build.h"

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static std::string cache_file(void)
{
    const char* sc = ps3_settings_str("graphics", "shader_cache", "D3D12_SHADER_CACHE", NULL);
    return !sc || !*sc || !strcmp(sc, "0") || ps3_settings_ieq(sc, "off") ? std::string() : std::string(sc);
}

/* What a build is good for: this executable and this driver. */
static std::string build_id(void)
{
    char exe[MAX_PATH], drv[96] = "", id[256];
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (GetModuleFileNameA(NULL, exe, sizeof exe)) GetFileAttributesExA(exe, GetFileExInfoStandard, &a);
    rsx_d3d12_driver_id(drv, sizeof drv);
    snprintf(id, sizeof id, "%08lx%08lx %lu %s", a.ftLastWriteTime.dwHighDateTime, a.ftLastWriteTime.dwLowDateTime,
             a.nFileSizeLow, drv);
    return id;
}

static std::string read_text(const std::string& path)
{
    char b[512];
    FILE* f = fopen(path.c_str(), "rb");
    const size_t n = f ? fread(b, 1, sizeof b, f) : 0;
    if (f) fclose(f);
    return std::string(b, n);
}

struct Programs {
    std::map<std::string, uint32_t> vp, fp;   /* the microcode; a fragment one's SET_SHADER_CONTROL bits */

    /* CgBinaryProgram, big-endian words: profile (7003 vertex, 7004 fragment), revision, size, parameters, their offset,
     * the program header's offset, the microcode's size and offset. */
    void scan(const std::string& path)
    {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return;
        std::vector<uint8_t> d;
        uint8_t chunk[65536];
        for (size_t n; (n = fread(chunk, 1, sizeof chunk, f)) > 0;) d.insert(d.end(), chunk, chunk + n);
        fclose(f);
        for (size_t o = 0; o + 32 <= d.size(); o += 4) {
            const uint8_t* p = d.data() + o;
            const uint32_t prof = be32(p), size = be32(p + 8), head = be32(p + 20), n = be32(p + 24), at = be32(p + 28);
            if ((prof != 7003 && prof != 7004) || size > d.size() - o || !n || n > 65536 || (n & 15) || at > size ||
                n > size - at || head > size || size - head < 24)
                continue;
            const std::string u((const char*)p + at, n);
            if (prof == 7003) { vp[u] = 0; continue; }
            const uint8_t* h = p + head;   /* CgBinaryFragmentProgram: +19 the output in h0, +20 it writes the depth */
            fp[u] = (h[19] ? 0u : 0x40u) | (h[20] ? 0xEu : 0u);
        }
    }
    void scan_dir(const std::string& dir, const char* pattern)
    {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((dir + "/" + pattern).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) scan(dir + "/" + fd.cFileName);
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
};

static int warm_go_on(uint32_t, uint32_t) { return 1; }

int origins_build_shaders(const char* vfs_root, const char* elf_dir)
{
    const DWORD t0 = GetTickCount();
    const std::string sc = cache_file(), id = build_id();
    if (sc.empty()) { printf("[shaders] no shader cache in the settings\n"); return 1; }
    Programs g;
    g.scan_dir(std::string(vfs_root) + "/PS3_GAME/USRDIR/data/common/shaders", "*");
    if (elf_dir) g.scan_dir(elf_dir, "*.elf");
    std::vector<const uint8_t*> p;
    std::vector<uint32_t> n, ctrl;
    for (const auto& v : g.vp) { p.push_back((const uint8_t*)v.first.data()); n.push_back((uint32_t)v.first.size()); }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const int threads = si.dwNumberOfProcessors > 2 ? (int)si.dwNumberOfProcessors - 1 : 1;
    uint32_t st[3] = {}, compiled = 0;
    char why[320] = "";
    if (rsx_d3d12_precompile_vertex_programs(p.data(), n.data(), (uint32_t)p.size(), threads, NULL, st, why, sizeof why)) {
        printf("[shaders] vertex programs: %s\n", why);
        return 1;
    }
    printf("[shaders] %u vertex programs: %u compiled, %u had, %u failed, %lu ms\n", (unsigned)p.size(), st[0], st[1], st[2],
           GetTickCount() - t0);
    compiled += st[0];
    p.clear(); n.clear();
    for (const auto& v : g.fp) {
        p.push_back((const uint8_t*)v.first.data());
        n.push_back((uint32_t)v.first.size());
        ctrl.push_back(v.second);
    }
    if (rsx_d3d12_prebuild_fragment_programs(p.data(), n.data(), ctrl.data(), NULL, (uint32_t)p.size(), threads, 0, NULL, st,
                                             why, sizeof why))
        printf("[shaders] fragment programs: %s\n", why);
    else {
        printf("[shaders] %u fragment programs: %u compiled, %u had, %u failed, %lu ms\n", (unsigned)p.size(), st[0], st[1],
               st[2], GetTickCount() - t0);
        compiled += st[0];
    }
    if (compiled) return ORIGINS_SHADERS_AGAIN;   /* the files are read at a process's start: the driver's part in the next */
    if (rsx_d3d12_warm_driver(1, p.data(), n.data(), ctrl.data(), NULL, (uint32_t)p.size(), threads, warm_go_on, st, why,
                              sizeof why))
        printf("[shaders] driver: %s\n", why);
    else
        printf("[shaders] driver: %u vertex, %u fragment, %u failed, %lu ms\n", st[0], st[1], st[2], GetTickCount() - t0);
    if (FILE* f = fopen((sc + ".built").c_str(), "wb")) { fwrite(id.data(), 1, id.size(), f); fclose(f); }
    return 0;
}

void origins_shaders_ready(void)
{
    const char* off = getenv("ORIGINS_SHADER_BUILD");
    const std::string sc = cache_file();
    if (sc.empty() || (off && *off == '0') || read_text(sc + ".built") == build_id()) return;
    char exe[MAX_PATH];
    if (!GetModuleFileNameA(NULL, exe, sizeof exe)) return;
    std::string cmd = std::string("\"") + exe + "\" --build-shaders";
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    const DWORD t0 = GetTickCount();
    printf("[shaders] building them for this version and driver\n");
    fflush(stdout);
    DWORD rc = ORIGINS_SHADERS_AGAIN;
    for (int i = 0; i < 2 && rc == ORIGINS_SHADERS_AGAIN; i++) {
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessA(exe, cmd.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return;
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &rc);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    printf("[shaders] done in %lu ms, exit code %lu\n", GetTickCount() - t0, rc);
}

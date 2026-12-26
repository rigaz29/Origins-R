/* The port's folders, the player's disc and the running of a game (session.h). */
#include <windows.h>
#include <initguid.h>
#include <virtdisk.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "session.h"

static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

/* The folder a launcher that keeps its games' files together gives: RecompLauncher's (recomplauncher.json). Empty without. */
static const std::wstring& given_home(void)
{
    static const std::wstring dir = [] {
        wchar_t d[1024];
        const DWORD n = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", d, 1024);
        std::wstring s(d, n < 1024 ? n : 0);
        std::replace(s.begin(), s.end(), L'/', L'\\');
        while (!s.empty() && s.back() == L'\\') s.pop_back();
        return s;
    }();
    return dir;
}

const wchar_t* session_home(void)
{
    static std::wstring home = given_home();
    if (home.empty()) {
        wchar_t exe[MAX_PATH] = L"";
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        home = exe;
        home.resize(home.find_last_of(L'\\') == std::wstring::npos ? 0 : home.find_last_of(L'\\'));
        const std::wstring up = home.substr(0, home.find_last_of(L'\\'));
        if (!exists(home + L"\\gamedata") && !exists(home + L"\\portable.txt")) {
            wchar_t data[MAX_PATH] = L"";
            if (exists(up + L"\\scripts\\origins.py")) home = up;
            else if (GetEnvironmentVariableW(L"LOCALAPPDATA", data, MAX_PATH)) home = std::wstring(data) + L"\\Origins-R";
        }
    }
    return home.c_str();
}

static std::wstring at(const wchar_t* name) { return std::wstring(session_home()) + L"\\" + name; }

static std::string utf8(const std::wstring& w)
{
    std::string s((size_t)WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], (int)s.size(), NULL, NULL);
    s.resize(strlen(s.c_str()));
    return s;
}

static void env_file(const char* name, const std::wstring& path)
{
    if (!getenv(name)) _putenv_s(name, utf8(path).c_str());   /* the code page is UTF-8: origins.manifest */
}

void session_environment(void)
{
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (wchar_t* s = wcsrchr(exe, L'\\')) *s = 0;
    for (const wchar_t* d : { L"", L"\\logs", L"\\gamedata", L"\\gamedata\\dev_hdd0", L"\\gamedata\\dev_hdd0\\home",
                              L"\\gamedata\\dev_hdd0\\home\\00000001", L"\\gamedata\\dev_hdd0\\home\\00000001\\savedata" })
        CreateDirectoryW((std::wstring(session_home()) + d).c_str(), NULL);
    env_file("PS3_VFS_ROOT", at(L"vfs"));
    env_file("PS3_HDD0_ROOT", at(L"gamedata\\dev_hdd0"));
    env_file("ORIGINS_ELF_DIR", at(L"gamedata\\elf"));
    env_file("ORIGINS_SETTINGS", at(L"origins-r.ini"));
    env_file("ORIGINS_CODE_DIR", at(L"game-code"));
    if (!given_home().empty()) {   /* its backups leave out cache; the others it has buttons for */
        for (const wchar_t* d : { L"cache", L"mods", L"screenshots" }) CreateDirectoryW(at(d).c_str(), NULL);
        env_file("D3D12_SHADER_CACHE", at(L"cache\\d3d12_shader_cache.bin"));
    }
    env_file("D3D12_SHADER_CACHE", (exists(at(L"scripts\\origins.py")) ? std::wstring(exe) : session_home()) + L"\\d3d12_shader_cache.bin");
}

int session_programs_ready(void)
{
    const char* dir = getenv("ORIGINS_ELF_DIR");
    for (int i = 0; dir && i < 3; i++) {
        const std::string f = std::string(dir) + "/" + origins_program_name(i) + ".elf";
        if (GetFileAttributesA(f.c_str()) == INVALID_FILE_ATTRIBUTES) return 0;
    }
    return dir != NULL;
}

/* --- the disc ----------------------------------------------------------------------------------------------------- */

static const char k_title[] = "BCUS98289";

/* A folder that holds this game's PS3_GAME: 1, another game's 0, none -1. PARAM.SFO is a table of keys and values;
 * the title's id is the only text of its form in it. */
static int is_game(const std::wstring& dir)
{
    FILE* f = _wfopen((dir + L"\\PS3_GAME\\PARAM.SFO").c_str(), L"rb");
    if (!f) return -1;
    char b[8192];
    const size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    const char* end = b + n;
    return std::search(b, (char*)end, k_title, k_title + sizeof k_title - 1) != end;
}

const wchar_t* session_disc_path(void)
{
    static wchar_t path[1024];
    path[0] = 0;
    FILE* f = _wfopen(at(L"gamedata\\disc.txt").c_str(), L"rb");
    if (!f) return path;
    char b[3072];
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) n--;
    b[n] = 0;
    MultiByteToWideChar(CP_UTF8, 0, b, -1, path, 1024);
    return path;
}

/* The folder with the PS3_GAME the games are played from. */
static std::wstring& disc_root(void)
{
    static std::wstring dir = at(L"vfs");
    return dir;
}

std::wstring session_game(void) { return disc_root() + L"\\PS3_GAME"; }

/* The drive ("E:") Windows shows the image on, mounted first if it is not; "" if it cannot be. It stays mounted after
 * the launcher, as one opened in Explorer does; with a given home, only until this process ends. */
static std::wstring mount(const wchar_t* iso)
{
    VIRTUAL_STORAGE_TYPE t = { VIRTUAL_STORAGE_TYPE_DEVICE_ISO, VIRTUAL_STORAGE_TYPE_VENDOR_MICROSOFT };
    HANDLE h = NULL;
    DWORD e = OpenVirtualDisk(&t, iso, VIRTUAL_DISK_ACCESS_READ, OPEN_VIRTUAL_DISK_FLAG_NONE, NULL, &h);
    if (e) { printf("[disc] OpenVirtualDisk: error %lu\n", e); return L""; }
    wchar_t dev[256];
    ULONG size = sizeof dev;
    if (GetVirtualDiskPhysicalPath(h, &size, dev)) {
        const bool stays = given_home().empty();
        e = AttachVirtualDisk(h, NULL, (ATTACH_VIRTUAL_DISK_FLAG)(ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY |
                              (stays ? ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME : 0)), 0, NULL, NULL);
        size = sizeof dev;
        if (!e) e = GetVirtualDiskPhysicalPath(h, &size, dev);
        if (!e && !stays) h = NULL;   /* open until the process ends, and the image mounted with it */
    }
    if (h) CloseHandle(h);
    if (e) { printf("[disc] AttachVirtualDisk: error %lu\n", e); return L""; }
    const wchar_t* digits = wcspbrk(dev, L"0123456789");   /* \\.\CDROM1 */
    const DWORD want = digits ? wcstoul(digits, NULL, 10) : ~0u;
    for (int tries = 0; tries < 50; tries++, Sleep(100))   /* its letter comes a moment later */
        for (wchar_t c = L'A'; c <= L'Z'; c++) {
            const wchar_t root[] = { c, L':', L'\\', 0 }, vol[] = { L'\\', L'\\', L'.', L'\\', c, L':', 0 };
            if (GetDriveTypeW(root) != DRIVE_CDROM) continue;
            HANDLE d = CreateFileW(vol, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            STORAGE_DEVICE_NUMBER n = {};
            DWORD got = 0;
            const BOOL ok = d != INVALID_HANDLE_VALUE &&
                            DeviceIoControl(d, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &n, sizeof n, &got, NULL);
            if (d != INVALID_HANDLE_VALUE) CloseHandle(d);
            if (ok && n.DeviceNumber == want && is_game(std::wstring(root, 2)) >= 0) return std::wstring(root, 2);
        }
    return L"";
}

/* vfs/PS3_GAME, a junction to the disc's; one to somewhere else is replaced, a real folder is left alone. */
static bool link_game(const std::wstring& dir)
{
    const std::wstring link = at(L"vfs\\PS3_GAME");
    const DWORD a = GetFileAttributesW(link.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (!(a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        RemoveDirectoryW(link.c_str());   /* the junction alone */
    }
    CreateDirectoryW(at(L"vfs").c_str(), NULL);
    wchar_t cmd[MAX_PATH], sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(cmd, MAX_PATH, L"%ls\\cmd.exe", sys);
    std::wstring line = std::wstring(L"cmd.exe /d /c mklink /J \"") + link + L"\" \"" + dir + L"\\PS3_GAME\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(cmd, &line[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return is_game(at(L"vfs")) == 1;
}

static int disc_open(const wchar_t* path)
{
    const DWORD a = GetFileAttributesW(path);
    if (a == INVALID_FILE_ATTRIBUTES) return DISC_MISSING;
    std::wstring dir = path;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        dir = mount(path);
        if (dir.empty()) return DISC_MOUNT;
    }
    while (!dir.empty() && dir.back() == L'\\') dir.pop_back();
    const size_t slash = dir.find_last_of(L'\\');
    if (slash != std::wstring::npos && !_wcsicmp(dir.c_str() + slash + 1, L"PS3_GAME")) dir.resize(slash);   /* that folder itself */
    if (is_game(dir) != 1) return DISC_OTHER;
    if (given_home().empty()) return link_game(dir) ? DISC_OK : DISC_LINK;
    /* No link in a folder somebody else copies, moves and deletes: it would take the disc's files for the player's. */
    disc_root() = dir;
    _putenv_s("PS3_VFS_ROOT", utf8(dir).c_str());
    return DISC_OK;
}

int session_disc(void)
{
    if (is_game(disc_root()) == 1) return DISC_OK;
    const wchar_t* p = session_disc_path();
    return *p ? disc_open(p) : DISC_NONE;
}

int session_disc_use(const wchar_t* path)
{
    const int r = disc_open(path);
    if (r != DISC_OK) return r;
    CreateDirectoryW(at(L"gamedata").c_str(), NULL);
    if (FILE* f = _wfopen(at(L"gamedata\\disc.txt").c_str(), L"wb")) {
        fprintf(f, "%s\n", utf8(path).c_str());
        fclose(f);
    }
    return DISC_OK;
}

/* --- a game ------------------------------------------------------------------------------------------------------- */

/* logs\play-<time>.log, inheritable; the launcher's older ones but the newest 20 go. */
static HANDLE open_log(void)
{
    const std::wstring dir = at(L"logs");
    CreateDirectoryW(dir.c_str(), NULL);
    std::vector<std::wstring> old;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\play-*.log").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do old.push_back(fd.cFileName);
        while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(old.begin(), old.end());
    for (size_t i = 0; i + 20 <= old.size(); i++) DeleteFileW((dir + L"\\" + old[i]).c_str());
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf(name, 64, L"\\play-%04d%02d%02d-%02d%02d%02d.log", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    h = CreateFileW((dir + name).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : h;
}

struct Look { DWORD pid; bool found; };
static BOOL CALLBACK look(HWND w, LPARAM l)
{
    Look* k = (Look*)l;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != k->pid || !IsWindowVisible(w)) return TRUE;
    k->found = true;
    return FALSE;
}

long long session_play(int program, int x, int y, void (*shown)(void))
{
    char b[64];
    snprintf(b, sizeof b, "%d,%d", x, y);
    _putenv_s("ORIGINS_OPEN_AT", b);
    _putenv_s("ORIGINS_SUPERVISED", "1");
    HANDLE log = open_log();
    wchar_t exe[MAX_PATH], line[MAX_PATH + 64];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    DWORD code = 0;
    for (;;) {
        swprintf(line, MAX_PATH + 64, L"\"%ls\" --game %hs", exe, origins_program_name(program));
        STARTUPINFOW si = {};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = log;
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, session_home(), &si, &pi)) {
            if (log) CloseHandle(log);
            return -1;
        }
        CloseHandle(pi.hThread);
        AllowSetForegroundWindow(pi.dwProcessId);   /* its window comes to the front in the launcher's place */
        Look k = { pi.dwProcessId, false };
        while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {
            if (k.found) continue;
            EnumWindows(look, (LPARAM)&k);
            if (k.found && shown) shown();
        }
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        if (code < ORIGINS_EXIT_SPAWN || code >= ORIGINS_EXIT_SPAWN + 3) break;
        program = (int)(code - ORIGINS_EXIT_SPAWN);
    }
    if (log) CloseHandle(log);
    return code;
}

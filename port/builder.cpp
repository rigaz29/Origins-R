/*
 * The games' code, built on the player's PC (builder.h).
 *
 * A release has none of it. Its kit folder, beside the executable, has a Python, clang-cl and lld-link, the lifter and
 * the runtime's headers: kit.py makes the three DLLs in <home>/game-code with them, from the player's disc, and says how
 * far it is in lines that start with "@". It and every compiler it starts run in one job, which ends with this program.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mutex>
#include <string>
#include "builder.h"
#include "game_module.h"
#include "session.h"

static const char* const k_programs[] = { "menu", "coo", "gos" };

static std::mutex s_lock;
static Build s_state;
static HANDLE s_job;
static void (*s_changed)(void);

static std::wstring exe_folder(void)
{
    wchar_t p[1024] = L"";
    GetModuleFileNameW(NULL, p, 1024);
    if (wchar_t* s = wcsrchr(p, L'\\')) *s = 0;
    return p;
}

static std::wstring code_folder(void) { return std::wstring(session_home()) + L"\\game-code"; }
std::wstring builder_log(void) { return code_folder() + L"\\build.log"; }

static long long size_of(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return -1;
    return (long long)a.nFileSizeHigh << 32 | a.nFileSizeLow;
}

static std::string text_of(const std::wstring& path)
{
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return "";
    char b[2048];
    const size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    return std::string(b, n);
}

/* The value of a line "key=value"; "" without one. */
static std::string line_of(const std::string& t, const std::string& key)
{
    for (size_t i = 0; i < t.size();) {
        size_t e = t.find('\n', i);
        if (e == std::string::npos) e = t.size();
        if (!t.compare(i, key.size() + 1, key + "=")) return t.substr(i + key.size() + 1, e - i - key.size() - 1);
        i = e + 1;
    }
    return "";
}

int builder_code(void)
{
    const std::wstring exe = exe_folder(), dir = code_folder();
    int beside = 0;   /* a build from source has them there */
    for (const char* p : k_programs) beside += size_of(exe + L"\\origins_" + std::wstring(p, p + strlen(p)) + L".dll") > 0;
    if (beside == 3) return CODE_READY;
    std::string kit = text_of(exe + L"\\kit\\kit-id.txt");
    while (!kit.empty() && (kit.back() == '\n' || kit.back() == '\r')) kit.pop_back();
    const std::string built = text_of(dir + L"\\built.txt");
    const int lacking = kit.empty() ? CODE_NO_KIT : CODE_NONE;
    if (built.empty()) return lacking;
    if (atoi(line_of(built, "abi").c_str()) != GAME_MODULE_ABI || (!kit.empty() && line_of(built, "kit") != kit))
        return kit.empty() ? CODE_NO_KIT : CODE_OLD;
    for (const char* p : k_programs) {
        const std::string name = std::string("origins_") + p + ".dll", v = line_of(built, name);
        if (v.empty() || size_of(dir + L"\\" + std::wstring(name.begin(), name.end())) != atoll(v.c_str())) return lacking;
    }
    return CODE_READY;
}

Build builder_state(void)
{
    std::lock_guard<std::mutex> g(s_lock);
    return s_state;
}

struct Run { HANDLE proc, out; };

static void take_line(const std::string& l, std::string& last, bool& done)
{
    std::lock_guard<std::mutex> g(s_lock);
    int pm, left, at = 0;
    if (sscanf(l.c_str(), "@progress %d %d %n", &pm, &left, &at) == 2 && at) {
        s_state.permille = pm;
        s_state.left = left;
        s_state.what = l.substr((size_t)at);
    } else if (!l.compare(0, 7, "@error ")) {
        s_state.error = l.substr(7);
    } else if (!l.compare(0, 5, "@done")) {
        done = true;
    } else if (!l.empty()) {
        last = l;   /* Python's own complaint, if it could not even start the script */
    }
}

static DWORD WINAPI reader(LPVOID p)
{
    const Run r = *(Run*)p;
    delete (Run*)p;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);   /* the PC stays awake for it */
    std::string buf, last;
    bool done = false;
    char b[1024];
    for (DWORD n; ReadFile(r.out, b, sizeof b, &n, NULL) && n;) {
        buf.append(b, n);
        for (size_t e; (e = buf.find('\n')) != std::string::npos;) {
            std::string l = buf.substr(0, e);
            buf.erase(0, e + 1);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            take_line(l, last, done);
        }
        s_changed();
    }
    CloseHandle(r.out);
    WaitForSingleObject(r.proc, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(r.proc, &code);
    CloseHandle(r.proc);
    {
        std::lock_guard<std::mutex> g(s_lock);
        CloseHandle(s_job);
        s_job = NULL;
        s_state.running = false;
        if (!done && s_state.error.empty() && !s_state.stopped) {
            char c[64];
            snprintf(c, sizeof c, "The build ended unexpectedly (0x%lX)", code);
            s_state.error = last.empty() ? c : last;
        }
    }
    SetThreadExecutionState(ES_CONTINUOUS);
    s_changed();
    return 0;
}

bool builder_start(const std::wstring& rpcs3, void (*changed)(void))
{
    std::lock_guard<std::mutex> g(s_lock);
    if (s_state.running) return false;
    s_state = Build{ false, false, 0, -1, "", "" };
    s_changed = changed;
    const std::wstring kit = exe_folder() + L"\\kit", home = session_home(), py = kit + L"\\python\\python.exe";
    std::wstring line = L"\"" + py + L"\" -E -s -B -X utf8 \"" + kit + L"\\scripts\\kit.py\" build --game \"" + home +
                        L"\\vfs\\PS3_GAME\" --home \"" + home + L"\"";
    if (!rpcs3.empty()) line += L" --rpcs3 \"" + rpcs3 + L"\"";
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    s_job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim = {};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    PROCESS_INFORMATION pi = {};
    bool ok = s_job && SetInformationJobObject(s_job, JobObjectExtendedLimitInformation, &lim, sizeof lim) &&
              CreatePipe(&rd, &wr, &sa, 0) && SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    if (ok) {
        STARTUPINFOW si = {};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = wr;
        ok = CreateProcessW(py.c_str(), &line[0], NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS,
                            NULL, kit.c_str(), &si, &pi) != 0;
    }
    const DWORD err = GetLastError();
    if (wr) CloseHandle(wr);
    if (ok && !AssignProcessToJobObject(s_job, pi.hProcess)) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        ok = false;
    }
    if (ok) {
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        s_state.running = true;
        if (HANDLE t = CreateThread(NULL, 0, reader, new Run{ pi.hProcess, rd }, 0, NULL)) {
            CloseHandle(t);
            return true;
        }
        s_state.running = false;
        CloseHandle(pi.hProcess);
    }
    if (rd) CloseHandle(rd);
    if (s_job) CloseHandle(s_job);
    s_job = NULL;
    char b[96];
    snprintf(b, sizeof b, "The Kit's Python could not be started (error %lu)", err);
    s_state.error = b;
    return false;
}

void builder_stop(void)
{
    std::lock_guard<std::mutex> g(s_lock);
    if (!s_state.running || !s_job) return;
    s_state.stopped = true;
    TerminateJobObject(s_job, 1);
}

/* What the port was doing when the picture stood still (stall_log.h). */
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps3emu/thread_name.h"
#include "stall_log.h"

static volatile long* s_presented;
static DWORD s_limit = 300;

/* The thread is stopped only while its registers are read: unwinding takes locks it may hold. The stack is read as the
 * thread goes on, so one that runs gives a wrong frame now and then, and one that waits, the kind looked for, none. */
static int unwind(CONTEXT c, DWORD64* out, int max)
{
    int n = 0;
    __try {
        while (n < max && c.Rip) {
            out[n++] = c.Rip;
            DWORD64 base, frame;
            void* data;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
            if (f) RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, NULL);
            else { c.Rip = *(DWORD64*)c.Rsp; c.Rsp += 8; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

static void print_thread(DWORD tid)
{
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!h) return;
    alignas(16) CONTEXT c;
    memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL;
    BOOL ok = FALSE;
    if (SuspendThread(h) != (DWORD)-1) {
        ok = GetThreadContext(h, &c);
        ResumeThread(h);
    }
    char name[64] = "";
    typedef HRESULT (WINAPI *get_desc_fn)(HANDLE, PWSTR*);
    static const get_desc_fn get_desc =
        (get_desc_fn)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
    PWSTR w = NULL;
    if (get_desc && SUCCEEDED(get_desc(h, &w)) && w) {
        snprintf(name, sizeof name, "%ls", w);
        LocalFree(w);
    }
    FILETIME t0, t1, k, u;
    unsigned long long cpu = 0;
    if (GetThreadTimes(h, &t0, &t1, &k, &u))
        cpu = (((unsigned long long)k.dwHighDateTime << 32 | k.dwLowDateTime) +
               ((unsigned long long)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000;
    CloseHandle(h);
    if (!ok) return;
    DWORD64 pc[28];
    const int n = unwind(c, pc, 28);
    char line[2048];
    int at = 0, ours = 0;
    for (int i = 0; i < n && at < (int)sizeof line - 80; i++) {
        HMODULE m = NULL;
        char path[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)pc[i], &m))
            GetModuleFileNameA(m, path, sizeof path);
        const char* file = strrchr(path, '\\');
        file = file ? file + 1 : path;
        if (!_strnicmp(file, "origins", 7)) ours = 1;
        at += snprintf(line + at, sizeof line - at, " %.32s+%llx", file, pc[i] - (DWORD64)m);
    }
    if (ours || name[0]) fprintf(stderr, "[stall]   %lu '%s' cpu %llu ms:%s\n", tid, name, cpu, line);
}

static void print_threads(void)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 e;
    e.dwSize = sizeof e;
    for (BOOL b = Thread32First(s, &e); b; b = Thread32Next(s, &e))
        if (e.th32OwnerProcessID == GetCurrentProcessId() && e.th32ThreadID != GetCurrentThreadId()) print_thread(e.th32ThreadID);
    CloseHandle(s);
}

/* The whole computer's processors at work since the last call, in percent. */
static int busy(void)
{
    static unsigned long long i0, a0;
    FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return -1;
    const unsigned long long idle = (unsigned long long)i.dwHighDateTime << 32 | i.dwLowDateTime,
                             all = ((unsigned long long)k.dwHighDateTime << 32 | k.dwLowDateTime) +
                                   ((unsigned long long)u.dwHighDateTime << 32 | u.dwLowDateTime);
    const int r = all > a0 ? (int)(100 - 100 * (idle - i0) / (all - a0)) : 0;
    i0 = idle;
    a0 = all;
    return r;
}

#define SHORT_MS 100   /* a gap that is told in one line */
#define SPAN_MS 5000   /* and the pictures of so long, when they are fewer than 57 a second */

static DWORD WINAPI watch(LPVOID)
{
    ps3_thread_name("stall log");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const ULONGLONG start = GetTickCount64();
    long seen = *s_presented;
    ULONGLONG since = start;
    ULONGLONG last = start, span = start;
    long span_n = seen;
    int told = 0;
    busy();
    for (;;) {
        Sleep(20);
        const ULONGLONG now = GetTickCount64();
        const long n = *s_presented;
        if (now - last > 150)   /* not this port: Windows did not run even this thread */
            fprintf(stderr, "[stall] %.1f s in: this thread's 20 ms took %llu ms\n", (now - start) / 1000.0, now - last);
        last = now;
        SYSTEMTIME t;
        GetLocalTime(&t);
        if (n != seen) {
            if (seen && now - since >= SHORT_MS)
                fprintf(stderr, "[stall] %02d:%02d:%02d, %.1f s in: the picture goes on after %llu ms\n", t.wHour, t.wMinute,
                        t.wSecond, (now - start) / 1000.0, now - since);
            seen = n;
            since = now;
            told = 0;
        } else if (n && now - since >= (told == 0 ? s_limit : told == 1 ? 1000u : 3000u) && told < 3) {
            fprintf(stderr, "[stall] %02d:%02d:%02d, %.1f s in: no picture for %llu ms\n", t.wHour, t.wMinute, t.wSecond,
                    (now - start) / 1000.0, now - since);
            print_threads();
            fflush(stderr);
            told++;
        }
        if (now - span >= SPAN_MS) {
            const int b = busy();
            const double fps = (n - span_n) * 1000.0 / (now - span);
            if (span_n && fps < 57)
                fprintf(stderr, "[stall] %02d:%02d:%02d, %.1f s in: %.1f pictures a second in the last %d s, processors %d%%\n",
                        t.wHour, t.wMinute, t.wSecond, (now - start) / 1000.0, fps, SPAN_MS / 1000, b);
            span = now;
            span_n = n;
        }
    }
}

void origins_stall_log_start(volatile long* presented)
{
    if (const char* e = getenv("ORIGINS_STALL_MS")) s_limit = (DWORD)atoi(e);
    s_presented = presented;
    if (s_limit) CloseHandle(CreateThread(NULL, 0, watch, NULL, 0, NULL));
}

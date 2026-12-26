/*
 * Origins-R -- the CPU check
 *
 * The game's code is built for AVX2 and FMA3, and some of it runs in constructors, so this is the exe's entry point: it
 * comes ahead of the C runtime. A CPU without them gets a message instead of an illegal instruction.
 */
#include <windows.h>
#include <intrin.h>

int mainCRTStartup(void* peb);

static int cpu_ok(void)
{
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return 0;
    __cpuid(r, 1);
    const int need = (1 << 27) | (1 << 28) | (1 << 12);   /* OSXSAVE, AVX, FMA3 */
    if ((r[2] & need) != need) return 0;
    unsigned lo, hi;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6) != 6) return 0;                          /* Windows saves the YMM registers */
    __cpuidex(r, 7, 0);
    return r[1] >> 5 & 1;                                 /* AVX2 */
}

int origins_entry(void* peb)
{
    if (!cpu_ok() && GetEnvironmentVariableW(L"RECOMPLAUNCHER", NULL, 0)) {   /* it shows what is printed, or the exit code's text */
        static const char why[] = "Origins-R needs a CPU with AVX2 and FMA3, and this PC's does not have them.\n";
        DWORD n;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), why, sizeof why - 1, &n, NULL);
        ExitProcess(22);
    }
    if (!cpu_ok()) {
        MessageBoxW(NULL, L"Origins-R needs a CPU with AVX2 and FMA3, and this PC's does not have them.", L"Origins-R",
                    MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    return mainCRTStartup(peb);
}

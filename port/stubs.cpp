/*
 * Origins-R -- firmware functions this title needs and the HLE library does not have
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ppu_context.h"
#include "session.h"

extern "C" void     ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*));
extern "C" uint32_t vm_read32(uint64_t a);
extern "C" uint8_t  vm_read8(uint64_t a);

/* The disc's programs, in the order of --game's names: scripts/origins.py, PROGRAMS. */
static const struct { const char* name; const char* file; } k_programs[] = {
    { "menu", "EBOOT.BIN" }, { "coo", "coo.ppu.self" }, { "gos", "gos.ppu.self" },
};

extern "C" int origins_program_index(const char* name)
{
    for (int i = 0; i < 3; i++)
        if (!strcmp(name, k_programs[i].name)) return i;
    return -1;
}

extern "C" const char* origins_program_name(int program) { return k_programs[program].name; }

static void guest_string(uint32_t ea, char* out, size_t n)
{
    size_t i = 0;
    for (; ea && i + 1 < n; i++)
        if (!(out[i] = (char)vm_read8(ea + i))) return;
    out[i] = 0;
}

/* sys_game_process_exitspawn2(path, argv, envp, data, size, prio, flags): the program ends and the one at path takes its
 * place, which is how the menu starts a game. The lifted code of each is a DLL at the same guest addresses, so the exe
 * starts again with the other one. The launcher (session.cpp) and scripts/origins.py run set ORIGINS_SUPERVISED and do
 * that themselves, on the exit code: the run stays one process at a time to them, in one log. */

static void exitspawn2(ppu_context* ctx)
{
    char path[512], arg[256];
    guest_string((uint32_t)ctx->gpr[3], path, sizeof path);
    printf("[exitspawn] %s, %llu bytes of data, priority %lld, flags 0x%llX\n", path, (unsigned long long)ctx->gpr[7],
           (long long)ctx->gpr[8], (unsigned long long)ctx->gpr[9]);
    for (int list = 4; list <= 5; list++) {
        const uint32_t v = (uint32_t)ctx->gpr[list];
        for (uint32_t i = 0; v && i < 32 && vm_read32(v + 4 * i); i++) {
            guest_string(vm_read32(v + 4 * i), arg, sizeof arg);
            printf("[exitspawn]   %s[%u] = %s\n", list == 4 ? "argv" : "envp", i, arg);
        }
    }
    const char* file = strrchr(path, '/');
    file = file ? file + 1 : path;
    int program = -1;
    for (int i = 0; i < 3; i++)
        if (!_stricmp(file, k_programs[i].file)) program = i;
    if (program < 0) {
        fprintf(stderr, "[exitspawn] not one of this disc's programs\n");
        fflush(stderr);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    fflush(stdout);
    fflush(stderr);
    if (getenv("ORIGINS_SUPERVISED")) TerminateProcess(GetCurrentProcess(), ORIGINS_EXIT_SPAWN + (unsigned)program);

    /* What this program's start set for itself is not the next one's. */
    _putenv_s("PS3_BOOT_PATH", "");
    _putenv_s("PS3_TITLE", "");
    wchar_t exe[MAX_PATH], line[MAX_PATH + 64];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf(line, MAX_PATH + 64, L"\"%ls\" --game %hs", exe, k_programs[program].name);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    const BOOL ok = CreateProcessW(exe, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    if (!ok) fprintf(stderr, "[exitspawn] could not start %s: error %lu\n", k_programs[program].name, GetLastError());
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), ok ? 0 : 1);
}

extern "C" void origins_register(void)
{
    ps3_hle_register_ctx(0x67F9FEDB, "sys_game_process_exitspawn2", exitspawn2);
}

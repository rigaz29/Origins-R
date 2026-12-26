/*
 * Origins-R -- the entry point
 *
 *   Origins-R.exe                    the launcher (launcher.cpp)
 *   Origins-R.exe --game menu|coo|gos [--elf <file>]
 *   Origins-R.exe --play menu|coo|gos [--disc=<image or folder>]
 *                                    the game without the launcher's window, with its disc and its log
 *   Origins-R.exe --prepare [--disc=<image or folder>] [--rpcs3=<rpcs3.exe>]
 *                                    what the launcher sets up before the first game, without a window (builder.h)
 *
 * Loads the DLL with the chosen program's lifted code (game_module.h), allocates the guest's memory, loads the
 * program's ELF, starts the frame clock and runs the entry. One process runs one of the disc's three programs; the menu
 * starting a game restarts the exe as that game (exitspawn, stubs.cpp).
 */
/* The lifter's header, for ppu_context. It comes first: everything below is written against that struct. */
#include "ppu_recomp.h"

/* The Win32 names -- Sleep, GetTickCount64, CreateThread, InterlockedIncrement,
 * VirtualAlloc, the scalar typedefs -- from one place. On Windows this is a
 * passthrough to <windows.h>; off Windows the toolkit's shim supplies the same
 * names over pthreads and mmap, so the call sites below are written once. */
#include "win32_compat.h"
#include "ps3emu/ps3_settings.h"
#include "shader_build.h"
#include "stall_log.h"
#include "game_menu.h"
#include "trophies.h"
#include "launcher.h"
#include "options.h"
#include "session.h"
#include "builder.h"
#include "version.h"
#include "ps3emu/thread_name.h"   /* ps3_thread_name: per-thread CPU tables and debuggers */
#include "ps3emu/ps3_ftrace.h"    /* ps3_ft_dump: write a PS3_FTRACE trace on quitting */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <intrin.h>    /* __cpuid */
#include <timeapi.h>   /* timeBeginPeriod: left out by WIN32_LEAN_AND_MEAN */
#include <tlhelp32.h>  /* the threads of this process: ORIGINS_HWATCH */

/* ---------------------------------------------------------------------------
 * What the scaffold gives this file
 * -----------------------------------------------------------------------*/
extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT (sys_initialize_tls, ...) */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);
void     cellGame_init_from_paramsfo(const char* sfo_path);  /* libs/system/cellGame.c */

/* This port's own. */
void     origins_register(void);              /* stubs.cpp */
int      origins_program_index(const char* name);
int      game_module_load(const char* program);  /* game_module_host.c */
void     game_module_sync(void);
void     ppu_mm_fix(const unsigned char* coh);   /* PPU_MM_LEAN */
const unsigned char* spu_coh_bits_publish(void);

extern const char* ppu_vfs_root;              /* host dir the PS3 mount points map into */

/* The status the guest handed to sys_process_exit. A title that exits that way
 * never returns through ppu_run, so this is only read on the path where the
 * entry function unwound instead. */
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

/* Host-provided symbols the runtime and the HLE libraries link against. */
uint8_t* vm_base = nullptr;
extern uint32_t ppu_vm_size;                  /* ppu_loader.cpp: the OOB guard */

/* Guest-callback dispatch. g_ps3_guest_caller is the hook the HLE runtime
 * calls back into recompiled code through -- cellSysutil events and the GCM
 * vblank/flip handlers. ppu_guest_call does the OPD -> dispatch. */
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);

/* The GCM half of the frame clock. */
void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);      /* drain get -> put */
unsigned cellGcm_flip_request_count(void);
void     cellGcm_fifo_kick_wait(unsigned ms); /* idle wait, woken by a kick */
}

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_d3d12_backend_open_on(int x, int y);
extern "C" void rsx_d3d12_backend_window_thread(int on);   /* before init */
extern "C" void origins_wide_start(void);   /* ultrawide.cpp, before init too */
extern "C" void origins_fps_counter_start(int program);   /* fps_counter.cpp, the same */
extern "C" void origins_textures_start(int program);   /* textures.cpp, and this */
extern "C" int  cellSail_playing(void);
extern "C" void ps3_audio_quiet(int on);
extern "C" void ps3_pad_filter_read(void);
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);
extern "C" void rsx_d3d12_backend_record_ahead(void);
#  define rsx_backend_init    rsx_d3d12_backend_init
#  define rsx_backend_present rsx_d3d12_backend_present
#  define rsx_backend_pump    rsx_d3d12_backend_pump_messages
#  define rsx_backend_record_ahead rsx_d3d12_backend_record_ahead
#  define RSX_BACKEND_NAME    "D3D12"

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
/* The flat VM must span every region the PS3 memory map uses, not just the
 * game image: sys_ppu_thread_create puts thread stacks at 0xD0000000, so a
 * smaller arena makes every spawned thread's stack access out of bounds. */
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
/* What all three programs draw at: their display buffers. The window is another matter (load_settings). */
#define DISPLAY_WIDTH  1920
#define DISPLAY_HEIGHT 1080

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
/* On real hardware the RSX raises a vblank interrupt about 60 times a second
 * and that is what drives the game's frame loop. With no RSX it is synthesized
 * here: a host thread calls cellGcmTickVBlank/TickFlip, which invoke the
 * handlers the guest registered, and drains the GCM FIFO. Without this the
 * title initialises, registers its handlers and then waits forever.
 *
 * The ticks are driven off real elapsed time rather than off how long present()
 * took. A hidden or occluded window makes present block hard, and pacing the
 * ticks behind it paces the whole game behind it. */
static volatile LONG g_frames_presented = 0;

/* Frames handed to the backend at a guest FLIP boundary -- one per frame the
 * guest actually finished. The presents made before the guest's first flip, so
 * a fresh window is not left blank through a long boot, carry no guest frame
 * and are deliberately not counted. */
extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

static void present_guest_frame(void)
{
    rsx_backend_present();
    /* This thread increments and guest threads read, so interlocked rather
     * than a volatile ++, which on arm64 is neither atomic nor a fence. */
    InterlockedIncrement(&g_frames_presented);
}

/* Microseconds for the frame clock. GetTickCount64 advances in steps of the
 * default ~15.6 ms timer tick, whatever timeBeginPeriod asks for, so "16 ms
 * since the last flip" read 15 for a 20 ms frame about one time in four and the
 * flip then waited for the next step: the title sat 10-13 ms on its flip
 * semaphore after the drain had reached the flip. The shim's GetTickCount64
 * off Windows already has fine resolution. */
static ULONGLONG clock_us(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&c);
    return (ULONGLONG)(c.QuadPart / freq.QuadPart) * 1000000ull
         + (ULONGLONG)(c.QuadPart % freq.QuadPart) * 1000000ull / (ULONGLONG)freq.QuadPart;
}

/* The window was closed, which is how a player quits. Nothing else stops the title, which went on running with no
 * window. Terminate rather than exit: guest threads are still running and may hold locks the exit path needs. */
static void rsx_window_check(void)
{
    if (rsx_backend_pump() == 0) return;
    fprintf(stderr, "[rsx] window closed, exiting\n");
    origins_menu_quit();
    if (g_ps3_ft.buf) ps3_ft_dump();   /* a PS3_FTRACE trace is written at exit, which terminating skips */
    fflush(stdout);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 0);
}

static DWORD WINAPI frame_clock(LPVOID program)
{
    ps3_thread_name("frame clock");   /* vblank ticks, the RSX drain and presents */
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "Origins-R";

    /* Not this thread's: held by the title bar, it would hold the game. */
    origins_wide_start();
    origins_fps_counter_start((int)(INT_PTR)program);
    origins_textures_start((int)(INT_PTR)program);
    rsx_d3d12_backend_window_thread(1);
    int rsx_ok = (rsx_backend_init(DISPLAY_WIDTH, DISPLAY_HEIGHT, title) == 0);
    fprintf(stderr, "[rsx] %s backend init %s\n", RSX_BACKEND_NAME,
            rsx_ok ? "OK -- window open" : "FAILED");

    unsigned  last_flip = 0;
    /* The vblank beat, 59.94 a second as a PS3's: beat n is due at
     * beat0 + n * 1001000 / 60 us, counted from the start so nothing drifts. */
    ULONGLONG beat0 = clock_us(), beats = 0;
    /* The title waits on its flip handler before building the next frame, so
     * every millisecond between the drain reaching a flip and the flip
     * completing is a millisecond it sits idle. Completing it only on the
     * next 16 ms beat cost ~8 ms a frame in gameplay. Complete it when the
     * drain reaches it, but no sooner than one vblank period after the previous
     * one, the least a PS3 leaves between two flips: at 16 ms both games ran at
     * 62 pictures a second, 3-4% fast. ORIGINS_FLIP_ON_BEAT=1 restores
     * beat-only completion. ORIGINS_FLIP_MIN_MS changes the period; 0, with
     * D3D12_VSYNC=0, lets the title run past 60 fps, for measuring it. */
    const bool flip_on_reach = getenv("ORIGINS_FLIP_ON_BEAT") == nullptr;
    ULONGLONG flip_min_us = 1001000ull / 60ull;   /* 16,683 us, as the beat */
    if (const char* e = getenv("ORIGINS_FLIP_MIN_MS")) flip_min_us = (ULONGLONG)atoi(e) * 1000;
    unsigned drain_poll_ms = 1;
    if (const char* e = getenv("ORIGINS_DRAIN_POLL_MS")) drain_poll_ms = (unsigned)atoi(e);
    ULONGLONG last_flip_us = 0;
    /* A flip the drain reached and the ticker took, still waiting for
     * flip_min_us. Nothing drains while it waits, so the frame presented when it is
     * released is still exactly that frame. */
    int held = 0;
    /* The menu over the game (game_menu.cpp) holds the title still: at its next flip, which is not completed until the
     * menu closes. Its picture is presented again meanwhile, for the menu on it, there are no vblanks and no sound.
     * A movie runs on a clock of its own and is let be. */
    bool paused = false;
    ULONGLONG paused_shown = 0;

    for (;;) {
        const bool hold = origins_menu_open() && !cellSail_playing();
        if (hold && held && rsx_ok) {
            if (!paused) ps3_audio_quiet(1);
            paused = true;
            if (clock_us() - paused_shown >= flip_min_us) {
                paused_shown = clock_us();
                ps3_pad_filter_read();
                present_guest_frame();
            }
            rsx_window_check();
            Sleep(1);
            continue;
        }
        if (paused) {
            paused = false;
            ps3_audio_quiet(0);
            beat0 = clock_us();
            beats = 0;
        }
        /* The title publishes a frame's commands at its flip and then waits
         * for the drain. Nothing kicks this wait when `put` moves, so every
         * millisecond of it is a millisecond the frame starts late: at 4 ms
         * the drain began 2-4 ms after each flip request. Check every 1 ms
         * (timeBeginPeriod(1) is set); an idle pass costs a few lock-free
         * reads. ORIGINS_DRAIN_POLL_MS overrides.
         *
         * A flip held for its period is completed at its time to the
         * microsecond: once it is under 2 ms away this pass spins to it, as the
         * wait can wake a millisecond late, which every flip would lose. */
        const ULONGLONG due = last_flip_us + flip_min_us, t = clock_us();
        if (!held || due > t + 2000) cellGcm_fifo_kick_wait(drain_poll_ms);
        else while (clock_us() < due) YieldProcessor();
        const ULONGLONG now = clock_us();

        int fired = 0;
        while ((long long)(now - (beat0 + beats * 1001000ull / 60ull)) >= 0 && fired < 240) {
            cellGcmTickVBlank();
            /* Not within a period of the last flip: the beat could complete a
             * second one right after one the drain had just completed. */
            const bool flip_ok = !hold && (!flip_on_reach || clock_us() - last_flip_us >= flip_min_us);
            if (flip_ok) cellGcmTickFlip();
            /* Present a pending flip BEFORE draining any further. The flip
             * fires at a get==put frame boundary on the guest thread, so the
             * batch held right now is exactly the completed frame; presenting
             * after the drain races the guest's next-frame writes and shows a
             * mixed one. */
            if (rsx_ok && !held) held = cellGcm_take_flip_pending();
            if (held && flip_ok) {
                held = 0;
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
                last_flip_us = now;
            }
            /* Drain the FIFO every tick. This is what writes the RSX sync-fence
             * labels the game's per-frame logic blocks on, so it has to keep
             * advancing at 60 Hz even while present() throttles. */
            if (rsx_ok && !held) cellGcm_rsx_process_fifo();
            beats++;
            fired++;
        }
        if (fired >= 240) { beat0 = now; beats = 0; }   /* fell too far behind -- resync */

        /* Drain at the outer cadence too, not only on the 16 ms tick: titles
         * fence every render pass on a label the drain writes, and one wave of
         * those at 16 ms apiece paces the guest into single-figure frame rates.
         * The real RSX writes them in microseconds. */
        if (rsx_ok && !flip_on_reach) {
            if (cellGcm_take_flip_pending()) {
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
                last_flip_us = now;
            }
            cellGcm_rsx_process_fifo();
        } else if (rsx_ok) {
            /* The drain may have reached a flip, here or on the beat above:
             * hold it, and drain no further while it is held. Once flip_min_us
             * has passed since the previous flip, complete it, then present that
             * frame. Completing first lets the title start its next frame
             * while the backend renders and presents (Present waits for the
             * monitor's vblank).
             *
             * A flip reached less than 16 ms after the previous one used to be
             * taken on the next pass by the present-only path above, without
             * completing it, and the title then waited for the next 16 ms beat
             * to complete it: 10-15 ms on its flip semaphore in about one frame
             * in six of God of War HD gameplay (the port this clock comes from). */
            if (!held) held = cellGcm_take_flip_pending();
            if (!held) {
                cellGcm_rsx_process_fifo();
                held = cellGcm_take_flip_pending();
            }
            if (held && !hold && clock_us() - last_flip_us >= flip_min_us) {
                held = 0;
                last_flip_us = clock_us();
                cellGcmTickFlip();
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
        }
        /* Record the frame's draws so far while the drain has caught up
         * (D3D12_RECORD_AHEAD), instead of all of them at the frame's end,
         * when the title is waiting for the drain to reach its flip. */
        if (rsx_ok) rsx_backend_record_ahead();
        if (rsx_ok) {
            rsx_window_check();
            /* Present on a guest flip. A present on a fixed clock can catch the
             * drain mid-frame and flash a partial one. Before the first flip
             * present freely, so the window is not blank during boot. */
            unsigned fc = cellGcm_flip_request_count();
            if (!held && fc != last_flip) {
                present_guest_frame();
                last_flip = fc;
            } else if (fc == 0) {
                rsx_backend_present();
            }
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
/* Demand-paging for the flat VM: reserve the whole 4 GB guest space, which
 * costs no commit, and commit each 64 KB page on first access. Every 32-bit
 * guest offset is then valid, so a garbage guest pointer reads zero instead of
 * killing the process. Faults outside the arena fall through untouched. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static bool alloc_guest_vm(void)
{
    AddVectoredExceptionHandler(1, vm_commit_veh);
    /* Top down, so above 4 GB: the runtime tells a guest address from a host pointer by its value in places. */
    vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE | MEM_TOP_DOWN, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
    return vm_base != nullptr;
}

/* ---------------------------------------------------------------------------
 * Main
 * -----------------------------------------------------------------------*/
static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

/* ---------------------------------------------------------------------------
 * Hang watchdog
 * -----------------------------------------------------------------------*/
/* ORIGINS_WATCHDOG="10,30,50": at each of those seconds after start, print which
 * HLE call every guest thread is inside and each thread's last direct-call lr.
 * A thread parked in sys_lwcond_wait or a semaphore shows up here and nowhere
 * else, since those waits don't log. */
extern "C" const char* g_hle_inflight[64];
extern "C" void ppu_report_guest_lrs(void);
extern "C" uint32_t vm_read32(uint64_t a);

/* ORIGINS_PEEK="ea[,ea...]": with the watchdog, also dump 0x80 bytes at each
 * address (hex), e.g. a queue or lock line a thread is spinning on. "*ea" is
 * what the pointer there points to, "**ea" one further. ea may start with a
 * register and have an offset, "*r30+c": those are printed where a store into
 * the null page is reported, for the thread that made it. */
static void peek_diag(const char* list, const ppu_context* ctx)
{
    for (const char* p = list; *p; ) {
        int deref = 0;
        while (*p == '*') { deref++; p++; }
        char* end;
        uint32_t ea;
        if (*p == 'r') {
            const unsigned long r = strtoul(p + 1, &end, 10);
            ea = ctx && r < 32 ? (uint32_t)ctx->gpr[r] : 0;
        } else {
            ea = (uint32_t)strtoul(p, &end, 16);
        }
        if (*end == '+') ea += (uint32_t)strtoul(end + 1, &end, 16);
        const char* item = p;
        while (deref && item > list && item[-1] == '*') item--;
        while (deref-- && ea) ea = vm_read32(ea);
        ea &= ~0xFu;
        fprintf(stderr, "[WATCHDOG]   peek %.*s = 0x%08X:", (int)(end - item), item, ea);
        for (uint32_t o = 0; o < 0x80; o += 4) {
            if (o % 16 == 0) fprintf(stderr, "\n[WATCHDOG]     +%02X:", o);
            fprintf(stderr, " %08X", vm_read32(ea + o));
        }
        fprintf(stderr, "\n");
        while (*p && *p != ',') p++;
        if (*p == ',') p++;
    }
}

extern "C" void (*g_ppu_null_store_hook)(const ppu_context*);
static void null_store_peek(const ppu_context* ctx) { peek_diag(getenv("ORIGINS_PEEK"), ctx); }

static DWORD WINAPI hang_watchdog(LPVOID arg)
{
    const char* spec = (const char*)arg;
    int elapsed = 0;
    for (const char* p = spec; *p; ) {
        int at = atoi(p);
        if (at > elapsed) { Sleep((DWORD)(at - elapsed) * 1000); elapsed = at; }
        fprintf(stderr, "[WATCHDOG] %ds\n", elapsed);
        for (unsigned t = 0; t < 64; t++)
            if (g_hle_inflight[t])
                fprintf(stderr, "[WATCHDOG]   guest-tid %-3u inside %s\n", t, g_hle_inflight[t]);
        ppu_report_guest_lrs();
        if (const char* pk = getenv("ORIGINS_PEEK")) peek_diag(pk, NULL);
        while (*p && *p != ',') p++;
        if (*p == ',') p++;
    }
    return 0;
}

/* ORIGINS_HWATCH=<hex ea>: every store into the four bytes there, whoever makes it (lifted code, a worker running SPU
 * code, the libraries), by the processor's own watchpoint. Needs no build of its own, and costs nothing in between.
 * ORIGINS_HWATCH_FROM=<seconds> arms it later: a heap address belongs to many things in turn. ORIGINS_HWATCH_READS=1: loads
 * from there too. */
extern "C" uint32_t ppu_prof_resolve_host(void* ra);
extern "C" PPU_THREAD_LOCAL ppu_context* g_active_ctx;
static uint32_t s_hwatch_ea;
static volatile uint32_t s_hwatch_seen;     /* the value after the last store that was caught, and its thread */
static ppu_context* volatile s_hwatch_ctx;
static volatile DWORD s_hwatch_tid;

/* ORIGINS_HBREAK=<hex ea>[,...]: up to four guest functions; each call of one is logged with its arguments, the strings
 * among them and who called, by the processor's breakpoints. ORIGINS_HBREAK_MAX lines for each (40), then a count of
 * calls every ORIGINS_HBREAK_MAX * 25. ORIGINS_HWATCH_FROM delays it too. Not with ORIGINS_HWATCH. */
extern "C" void* ppu_host_function(uint32_t a);
static uint32_t s_hbreak[4];
static int s_hbreak_n;

static void hbreak_hit(int i)
{
    static volatile LONG hits[4];
    static long max;
    if (!max) { const char* e = getenv("ORIGINS_HBREAK_MAX"); max = e && atol(e) > 0 ? atol(e) : 40; }
    const long n = InterlockedIncrement(&hits[i]);
    if (n > max) {
        if (n % (max * 25) == 0) fprintf(stderr, "[HBREAK] %08X: %ld calls\n", s_hbreak[i], n);
        return;
    }
    const ppu_context* c = g_active_ctx;
    if (!c) return;
    extern uint8_t* vm_base;
    char out[900];
    int o = snprintf(out, sizeof out, "[HBREAK] %08X tid=%d(", s_hbreak[i], (int)c->thread_id);
    for (int r = 3; r <= 8; r++) {
        const uint32_t v = (uint32_t)c->gpr[r];
        o += snprintf(out + o, sizeof out - o, "%s%X", r > 3 ? ", " : "", v);
        if (r > 5 || v < 0x10000 || v >= 0x40000000u) continue;
        int k = 0;
        while (k < 90 && vm_base[v + k] >= 0x20 && vm_base[v + k] < 0x7F) k++;
        if (k >= 4) o += snprintf(out + o, sizeof out - o, " \"%.*s\"", k, (const char*)vm_base + v);
    }
    o += snprintf(out + o, sizeof out - o, ") f1=%g <- %08X", c->fpr[1], (uint32_t)c->lr);
    uint32_t sp = (uint32_t)c->gpr[1];
    for (int k = 0; k < 9 && sp >= 0x10000; k++) {
        const uint32_t up = vm_read32(sp + 4);
        if (up <= sp || up - sp > 0x100000) break;
        if (k) o += snprintf(out + o, sizeof out - o, " %08X", vm_read32(up + 0x14));
        sp = up;
    }
    fprintf(stderr, "%s\n", out);
}

static LONG CALLBACK hwatch_hit(EXCEPTION_POINTERS* e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(e->ContextRecord->Dr6 & 15))
        return EXCEPTION_CONTINUE_SEARCH;
    if (s_hbreak_n) {
        for (int i = 0; i < s_hbreak_n; i++)
            if (e->ContextRecord->Dr6 & (1u << i)) hbreak_hit(i);
        e->ContextRecord->Dr6 = 0;
        e->ContextRecord->EFlags |= 0x10000;        /* RF: go on with the instruction itself */
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    s_hwatch_seen = vm_read32(s_hwatch_ea);
    s_hwatch_ctx = g_active_ctx;
    s_hwatch_tid = GetCurrentThreadId();
    static volatile LONG n;
    if (InterlockedIncrement(&n) <= 400) {
        void* pc = (void*)e->ContextRecord->Rip;
        HMODULE mod = NULL;
        char name[MAX_PATH] = "?";
        GetModuleHandleExA(6, (LPCSTR)pc, &mod);   /* from an address, no reference taken */
        if (mod) GetModuleFileNameA(mod, name, sizeof name);
        const char* base = strrchr(name, '\\');
        const ppu_context* c = g_active_ctx;
        fprintf(stderr, "[HWATCH] 0x%08X is now 0x%08X: %s+0x%llX guest-fn=0x%08X lr=0x%08X tid=%d host=%lu\n", s_hwatch_ea,
                vm_read32(s_hwatch_ea), base ? base + 1 : name, (unsigned long long)((char*)pc - (char*)mod),
                ppu_prof_resolve_host(pc), c ? (uint32_t)c->lr : 0, c ? (int)c->thread_id : -1, GetCurrentThreadId());
    }
    e->ContextRecord->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* The registers of one thread, from what is watched. */
static void hwatch_set(CONTEXT* c)
{
    extern uint8_t* vm_base;
    if (s_hbreak_n) {
        DWORD64* const dr[4] = { &c->Dr0, &c->Dr1, &c->Dr2, &c->Dr3 };
        c->Dr7 &= ~0xFFFF00FFull;
        for (int i = 0; i < s_hbreak_n; i++) {
            *dr[i] = (DWORD64)ppu_host_function(s_hbreak[i]);
            if (*dr[i]) c->Dr7 |= 1ull << (i * 2);           /* on, for execution */
        }
    } else {
        c->Dr0 = (DWORD64)(vm_base + s_hwatch_ea);
        static const int reads = getenv("ORIGINS_HWATCH_READS") != NULL;
        c->Dr7 = (c->Dr7 & ~0xF0003ull) | 1 | ((reads ? 0xFull : 0xDull) << 16);   /* on, for stores, four bytes */
    }
}

/* A thread arms itself as it starts: one that lives a few milliseconds is over before the scan below sees it. */
static volatile LONG s_hwatch_on;
static void NTAPI hwatch_thread_start(PVOID, DWORD why, PVOID)
{
    if (why != DLL_THREAD_ATTACH || !s_hwatch_on) return;
    CONTEXT c = {};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(GetCurrentThread(), &c)) return;
    hwatch_set(&c);
    SetThreadContext(GetCurrentThread(), &c);
}
#pragma comment(linker, "/INCLUDE:_tls_used")
#pragma comment(linker, "/INCLUDE:hwatch_tls_entry")
#pragma const_seg(".CRT$XLF")
extern "C" const PIMAGE_TLS_CALLBACK hwatch_tls_entry = hwatch_thread_start;
#pragma const_seg()

/* A store the processor does not report is one Windows itself made for the program (a file read, a system call's
 * result), or one through another mapping. This one looks at the value instead, and says where the last writer is. */
static DWORD WINAPI hwatch_poll(LPVOID)
{
    int said = 0;
    for (uint32_t was = vm_read32(s_hwatch_ea); said < 40; YieldProcessor()) {
        const uint32_t v = vm_read32(s_hwatch_ea);
        if (v == was) continue;
        was = v;
        HANDLE h = s_hwatch_tid ? OpenThread(THREAD_ALL_ACCESS, FALSE, s_hwatch_tid) : NULL;
        CONTEXT c = {};
        c.ContextFlags = CONTEXT_CONTROL | CONTEXT_DEBUG_REGISTERS;
        if (h) { SuspendThread(h); GetThreadContext(h, &c); ResumeThread(h); CloseHandle(h); }
        for (int i = 0; i < 2000 && s_hwatch_seen != v; i++) YieldProcessor();
        if (s_hwatch_seen == v) continue;
        const ppu_context* g = s_hwatch_ctx;
        fprintf(stderr, "[HWATCH] 0x%08X became 0x%08X unreported: thread %lu at %p guest-fn=0x%08X lr=0x%08X dr7=%llX\n",
                s_hwatch_ea, v, s_hwatch_tid, (void*)c.Rip, c.Rip ? ppu_prof_resolve_host((void*)c.Rip) : 0,
                g ? (uint32_t)g->lr : 0, (unsigned long long)c.Dr7);
        said++;
    }
    return 0;
}

static DWORD WINAPI hwatch_arm(LPVOID)
{
    if (const char* from = getenv("ORIGINS_HWATCH_FROM")) Sleep((DWORD)(atof(from) * 1000));
    AddVectoredExceptionHandler(1, hwatch_hit);
    s_hwatch_on = 1;
    if (!s_hbreak_n) CreateThread(NULL, 0, hwatch_poll, NULL, 0, NULL);
    static DWORD done[1024];
    int ndone = 0;
    for (;; Sleep(20)) {                            /* and the threads started later */
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 t = { sizeof t };
        for (BOOL ok = Thread32First(snap, &t); ok; ok = Thread32Next(snap, &t)) {
            if (t.th32OwnerProcessID != GetCurrentProcessId() || t.th32ThreadID == GetCurrentThreadId()) continue;
            int seen = 0;
            for (int i = 0; i < ndone; i++) seen |= done[i] == t.th32ThreadID;
            if (seen || ndone == 1024) continue;
            HANDLE h = OpenThread(THREAD_ALL_ACCESS, FALSE, t.th32ThreadID);
            if (!h) continue;
            CONTEXT c = {};
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (SuspendThread(h) != (DWORD)-1) {
                if (GetThreadContext(h, &c)) {
                    hwatch_set(&c);
                    if (SetThreadContext(h, &c)) done[ndone++] = t.th32ThreadID;
                }
                ResumeThread(h);
            }
            CloseHandle(h);
        }
        CloseHandle(snap);
    }
}

/* ---------------------------------------------------------------------------
 * The title's environment
 * -----------------------------------------------------------------------*/
/* A variable the title needs, unless the environment already has one. */
static void env_default(const char* name, const char* value)
{
    if (!getenv(name)) _putenv_s(name, value);
}

/* Starting values from the Ascension-R and God of War HD ports, whose reasons are in their main.cpp. Anything already
 * set wins, so a test can change each of these. */
/* origins-r.ini: ORIGINS_SETTINGS, else beside the executable. */
static void load_settings(void)
{
    char path[1100];
    const char* e = getenv("ORIGINS_SETTINGS");
    if (e && *e) {
        snprintf(path, sizeof path, "%s", e);
    } else {
        const DWORD n = GetModuleFileNameA(NULL, path, sizeof path);
        char* slash = n && n < sizeof path ? strrchr(path, '\\') : NULL;
        if (!slash) return;
        snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "origins-r.ini");
    }
    ps3_settings_load(path);
    ps3_settings_default("display", "window_size", "1280x720");
    const char* from = getenv("RECOMPLAUNCHER_MODE");   /* started from its full-screen view, on a couch */
    if (from && !strcmp(from, "bigpicture")) ps3_settings_default("display", "mode", "borderless");

    /* The runtime's own layout has the d-pad and the left stick on the same keys and none for the right stick, which
     * dodges, nor for L3 and R3. */
    for (int i = 0; i < origins_key_count(); i++) ps3_settings_default("keyboard", origins_key(i)->key, origins_key(i)->def);

    /* A draw whose shader is still being built waits for it. Left out until then, as the runtime has it by default, a
     * character or a piece of the scene blinked away for a few frames the first time some light or effect touched it.
     * Nearly none has to: they are built before the first start (shader_build.cpp). */
    ps3_settings_default("graphics", "shader_wait", "full");
    if (!strcmp(ps3_settings_str("graphics", "shader_wait", "D3D12_SHADER_WAIT", "off"), "full"))
        env_default("D3D12_ASYNC_WAIT_MS", "2000");     /* the blended ones too */
}

static void title_environment(int program)
{
    static const char* const boot[] = { "/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN", "/dev_bdvd/PS3_GAME/USRDIR/coo.ppu.self",
                                        "/dev_bdvd/PS3_GAME/USRDIR/gos.ppu.self" };
    static const char* const title[] = { "God of War: Origins Collection", "God of War: Chains of Olympus",
                                         "God of War: Ghost of Sparta" };
    env_default("PS3_BOOT_PATH", boot[program]);
    env_default("PS3_TITLE", title[program]);
    env_default("GCM_FLIPCB_ONTICK", "1");       /* the flip handler at the flip's completion, as hardware does */
    env_default("SCREEN_AS_TEX", "0");           /* display-sized textures are textures */
    env_default("GCM_PARK_GRACE_MS", "10000");
    env_default("GCM_FIFO_CATCHUP_BYTES", "0x1000000");   /* the drain stops at every flip: frames were cut in the middle of their text */
    env_default("GCM_FIFO_CIRCLE_PASSES", "0");
    env_default("GCM_SEMA_ACQUIRE", "1");
    env_default("RSX_DISPLAY_RT", "1");          /* each display buffer its own target, the flipped one presented */
    env_default("RSX_RT_READ", "0");             /* a new render target starts empty */
    env_default("VP_NOFIXPROJ", "1");            /* c[0..3] is the title's own matrix, whatever c[0].x is */
    env_default("GCM_FIFO_SEGMENT", "0x8000");   /* the command ring in 32 KB segments, as libgcm hands it out */
    env_default("D3D12_RECORD_AHEAD", "1");
    env_default("PS3_SAVEDATA_BACKUPS", "5");
    env_default("PS3_VERBOSE", "0");
    env_default("SPU_MFC_LOOKUP_CACHE", "1");
    env_default("SPU_IJMP_LOCAL", "1");
    env_default("SPU_DMA_REPEAT_SECS", "604800"); /* the job policy modules poll an empty list for as long as it is empty */
    _putenv_s("SPU_FLOAT_RZ", "1");              /* the lifted SPU code is built for it: SPU_FLOAT_RZ_ONLY */
}

/* The PC, for a log somebody sends. The graphics card is in it already. */
static void pc_line(void)
{
    int r[12] = {};
    char cpu[49] = "";
    for (int i = 0; i < 3; i++) __cpuid(r + 4 * i, (int)0x80000002u + i);
    memcpy(cpu, r, 48);
    MEMORYSTATUSEX m = { sizeof m };
    GlobalMemoryStatusEx(&m);
    OSVERSIONINFOW v = { sizeof v };
    typedef LONG (WINAPI *version_fn)(OSVERSIONINFOW*);   /* GetVersionEx tells what the manifest names */
    if (version_fn f = (version_fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) f(&v);
    printf("[pc] %s, %lu threads, %llu MB of memory, %llu free, Windows build %lu\n", cpu, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),
           m.ullTotalPhys >> 20, m.ullAvailPhys >> 20, v.dwBuildNumber);
}

static std::wstring wide(const char* s)   /* the code page is UTF-8: origins.manifest */
{
    std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], (int)w.size());
    w.resize(wcslen(w.c_str()));
    return w;
}

/* --play. The exit codes say why there was no game: recomplauncher.json has them. */
enum { EXIT_NO_DISC = 20, EXIT_NOT_BUILT = 21 };
static int play(const char* game, const std::wstring& disc)
{
    const int program = origins_program_index(game);
    if (program < 0) { printf("--play menu|coo|gos\n"); return 2; }
    if ((disc.empty() ? session_disc() : session_disc_use(disc.c_str())) != DISC_OK) return EXIT_NO_DISC;
    if (builder_code() != CODE_READY || !session_programs_ready()) return EXIT_NOT_BUILT;
    POINT p = {};
    GetCursorPos(&p);   /* on the monitor the player is at */
    return (int)session_play(program, p.x, p.y, NULL);
}

int main(int argc, char** argv)
{
    const char* elf = NULL;
    const char* game = "menu";
    session_environment();
    if (argc < 2) {
        load_settings();
        return origins_launcher();
    }
    const char* to_play = NULL;
    bool prepare = false;
    std::wstring disc, rpcs3;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--prepare"))                      prepare = true;
        else if (!strcmp(argv[i], "--play") && i + 1 < argc)    to_play = argv[++i];
        else if (!strncmp(argv[i], "--disc=", 7))               disc = wide(argv[i] + 7);
        else if (!strncmp(argv[i], "--rpcs3=", 8))              rpcs3 = wide(argv[i] + 8);
    }
    if (prepare) return builder_prepare(disc, rpcs3);
    if (to_play) return play(to_play, disc);
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--game"))     game = argv[++i];
        else if (!strcmp(argv[i], "--elf")) elf = argv[++i];
    }
    const bool build_shaders = argc > 1 && !strcmp(argv[1], "--build-shaders");
    const int program = origins_program_index(game);
    ppu_vfs_root = getenv("PS3_VFS_ROOT");
    char elf_buf[1100];
    if (const char* dir = elf ? NULL : getenv("ORIGINS_ELF_DIR")) {
        snprintf(elf_buf, sizeof elf_buf, "%s/%s.elf", dir, game);
        elf = elf_buf;
    }
    if (program < 0 || !elf || !ppu_vfs_root || !*ppu_vfs_root) {
        printf("usage: %s --game menu|coo|gos, with PS3_VFS_ROOT and ORIGINS_ELF_DIR set: scripts/origins.py run\n", argv[0]);
        return 2;
    }
    load_settings();
    title_environment(program);
    if (build_shaders) return origins_build_shaders(ppu_vfs_root, getenv("ORIGINS_ELF_DIR"));
    if (const char* p = getenv("ORIGINS_OPEN_AT")) {   /* the launcher's monitor */
        int x, y;
        if (sscanf(p, "%d,%d", &x, &y) == 2) rsx_d3d12_backend_open_on(x, y);
    }
    timeBeginPeriod(1);                 /* the default granularity, ~15.6 ms, stretches every shorter wait */
    setvbuf(stdout, NULL, _IONBF, 0);   /* no print is lost on a kill */
    printf("=== Origins-R %s: %s ===\n", ORIGINS_VERSION, game);
    pc_line();
    origins_shaders_ready();
    origins_menu_start(program);
    origins_trophies_start(program);

    if (!game_module_load(game)) return 1;
    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }
    ppu_mm_fix(spu_coh_bits_publish());
    const uint32_t entry = ppu_load_elf(elf);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n", elf);
        return 1;
    }
    game_module_sync();

    printf("[boot] VFS root: %s\n", ppu_vfs_root);
    char sfo[1100];
    snprintf(sfo, sizeof sfo, "%s/PS3_GAME/PARAM.SFO", ppu_vfs_root);
    cellGame_init_from_paramsfo(sfo);

    ppu_recomp_register();   /* lifted function table -> address map */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    lv2_init_syscalls();     /* the lv2 syscall table */
    origins_register();      /* after the library's, so this port's own win */

    g_ps3_guest_caller = harness_guest_caller;
    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, (LPVOID)(INT_PTR)program, 0, NULL);
    origins_stall_log_start(&g_frames_presented);
    if (const char* w = getenv("ORIGINS_HBREAK")) {
        for (char* q = (char*)w; *q && s_hbreak_n < 4; q += *q == ',') {
            const uint32_t a = (uint32_t)strtoul(q, &q, 16);
            if (a) s_hbreak[s_hbreak_n++] = a;
            else break;
        }
        if (s_hbreak_n) CreateThread(NULL, 0, hwatch_arm, NULL, 0, NULL);
    } else if (const char* w = getenv("ORIGINS_HWATCH")) {
        s_hwatch_ea = (uint32_t)strtoul(w, NULL, 16);
        CreateThread(NULL, 0, hwatch_arm, NULL, 0, NULL);
    }
    if (getenv("ORIGINS_PEEK")) g_ppu_null_store_hook = null_store_peek;
    if (const char* wd = getenv("ORIGINS_WATCHDOG"))
        CreateThread(NULL, 0, hang_watchdog, (LPVOID)wd, 0, NULL);
    { extern void ps3_sampler_start(void); ps3_sampler_start(); }   /* PS3_SAMPLE=<ms> */

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n", entry, STACK_TOP);
    const int rc = ppu_run(entry, STACK_TOP);
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
